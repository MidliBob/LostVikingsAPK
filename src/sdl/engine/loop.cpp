// loop.cpp — the frame loop: its phases, the blocking loops (viking switch, pause, the prompts), the game thread.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <thread>
#include <SDL2/SDL.h>
#include "engine/loop.h"
#include "app/lvx.h"
#include "app/parallax.h"
#include "app/ui_service.h"
#include "debug/probes.h"
#include "engine/camera.h"
#include "engine/fntest.h"
#include "engine/hud.h"
#include "engine/input.h"
#include "engine/level.h"
#include "engine/memory.h"
#include "engine/objects.h"
#include "engine/palette.h"
#include "engine/sound.h"
#include "engine/startup.h"
#include "engine/text.h"
#include "engine/video.h"
#include "engine/vm_collision.h"
#include "engine/vm_core.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "engine/vm_ops.h"
#include "headless/headless_dump.h"
#include "headless/headless_main.h"
#include "net/coop_engine.h"
#include "render.h"
#include "presenter.h"
#include "v2_ail.h"
#include "v2_callcount.h"   // M1 call-parity (#65)
#include "v2_coop.h"   // UX stage 8: per-player input words / active vikings (inert with one player)
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_input_recorder.h"
#include "v2_main.h"
#include "v2_native_opl.h"
#include "v2_net.h"   // UX stage 8 step 3: the per-frame hash of the lockstep
#include "v2_obj_view.h"
#include "v2_render_funcs.h"
#include "compose.h"
#include "v2_snes_sound.h"   // UX stage 10: the SNES DE sound option (hooks below)
#include "v2_stats.h"   // FRAME DELAY: the delay and the misses (STATS)
#include "v2_timing.h"
#include "v2_ui.h"
#include "verify/ds_verify.h"
#include "verify/judge.h"
#include "verify/psnap.h"
#include "verify/render_compare.h"
#include "verify/sfx_audit.h"
#include "verify/vm_trace.h"

bool v2_input_main_read = false;    // UX stage 8 tails: set around the frame's pre_vm input read (v2_coop.h)

// Forward declarations: what this file uses above its definition. (Nothing outside this file uses these; what other
// files use is in loop.h.)
void v2_render_callback();
void v2_run_pause_entry(uint8_t* shadow);
bool v2_run_pause_loop_iter_exit(uint8_t* shadow);
extern bool v2_pw_did_save_1450b;
extern std::atomic<int64_t> v2_dbg_signal_phase_calls;
extern std::atomic<int64_t> v2_dbg_phase_complete;
int v2_render_frame = 0;   // #32: deterministic render-frame index (see below)
static bool v2_pw_gate_1041c(const uint8_t* s); // fwd (V2_ONLY phase + fn-test)
bool v2_frame_active = false; // true between frame_begin and frame_end, false when JMP sub_11080 skips rest
bool v2_in_115d2_transition_render = false;  // #88: transition-path flag (see note at v2_game_loop_post_vm)

// ============================================================================
// sub_10130: VGA vsync wait. Original (DOS, eip 0x0130-0x0137):
//   loop: cmp word_3287c, 1; jge loop; retn
// word_3287c was DEC'd by the VGA vertical-retrace interrupt (sub_1797b)
// at ~60Hz, which also dispatched palette writes via off_17974[word_303DE]
// (sub_10fe6 / sub_10ffc / nullsub_1).
//
// Port architecture: no real vsync interrupt — game thread + render thread.
// Previously render thread imitated the interrupt by DEC'ing shadow[0xA39C]
// and dispatching shadow palette async. That raced with trace_compare
// snapshots (taken at op-N moments in respective game threads): if render
// fired between orig snapshot and v2 snapshot, the two saw different DEC
// counts → forced 0xA39C / 0x7EFE into v2_ds_hash_skip.
//
// Fix: render thread no longer touches DS. v2_vsync_wait_10130 (this function)
// sleeps one vsync (~16ms) and then calls v2_render_callback, which is
// the v2 mirror of orig sub_1797b (DEC word_3287c + palette dispatch on
// shadow). This mirrors orig sub_10130 m2c calling sub_1797b on real.
// Each game thread mutates its own DS only — orig writes match orig
// DECs 1:1, v2 mirror writes match v2 mirror DECs 1:1 → snapshots agree
// byte-for-byte. Game pacing stays ~60 FPS because game code calls
// sub_10130 at every page-flip site.
// ============================================================================
void v2_vsync_wait_10130(uint8_t* s) {
    v2_cc_v2_hit(0);   // M1 call-parity CC_10130 (#65)
    // #32 localization probe: entry counter value = deterministic iteration
    // count of this wait (v2_render_callback DECs once per loop pass).
    if (getenv("V2_FLIPTRACE")) {
        static long _wn = 0;
        // v2_dbg_pre_vm_iter: engine/loop.h
        fprintf(stderr, "V2-WAIT[%ld] f=%d a39c=%04X\n",
                ++_wn, v2_dbg_pre_vm_iter, v2gs(s).vsync_count());
    }
    {
        // #32 groove trap: always record (see the flip-site note).
        // v2_dbg_pre_vm_iter: engine/loop.h
        v2_flipring_push(2, (uint16_t)v2_dbg_pre_vm_iter,
                         v2gs(s).vsync_count(), 0,
                         __builtin_return_address(0));
    }
    while ((int16_t)v2gs(s).vsync_count() >= 1) {
        if (need_quit) return;
        // #61 native AIL: the DOS INT8 kept firing during vsync waits - every
        // blocking loop in the game funnels through here (fades, transitions,
        // level loads), so pumping per wait iteration keeps the sequencer fed
        // instead of building tick debt that would burst-replay afterwards
        // (user-audible: notes held long / swallowed around transitions).
        // V2_ONLY only: in default/verify mode ticks come solely from the
        // FRAME_BEGIN barrier so both worlds observe identical tick counts
        // at every mirrored chain call (deterministic frame pacing).
#ifdef V2_ONLY
        v2_nopl_pump();
#endif
#if defined(V2_ONLY) && !defined(HEADLESS)
        v2_tick_sleep();              // stage 6.3: single pacing source (v2_timing.h)
#elif defined(HEADLESS)
        // headless: no display → spin without pacing (the loop itself
        // generates the ticks). Tiny yield keeps the box responsive.
        SDL_Delay(0);
#else
        SDL_Delay(4);                 // test mode: faster verify
#endif
        v2_render_callback();         // mirrors orig sub_10130 → sub_1797b call
    }
}
// (#84 wave 5) pw-family pair: bare-entry + (input-iter + pw-iter)* + post.
static bool v2_pw_iter_body(uint8_t* shadow);
static void v2_pw_post_loop(uint8_t* shadow);
int v2_fntest_call_104a1(uint8_t* shadow, int max_iters) {
    // BARE sub_104a1 entry (eip 0x4A1-0x4C0): blink=0x11, quit_active=1,
    // glyph-dirty=1, DAC color 3 = white (0x3F triplet). The full prelude
    // (1450b save + QUIT? prints) belongs to the 1047C/103CA callers —
    // v2_pw_pre_loop mirrors THAT and is not part of this pair.
    v2gs(shadow).quit_blink(0x11);          // word_28925
    v2gs(shadow).quit_active(1);     // word_28923
    v2gs(shadow).glyph_dirty_b(1);          // byte_31A4B
    // DAC color 3 = white: OUT-only in the orig entry (no DS bytes; the
    // [7F0B]-mirror writes belong to the 1041C/10389 callers).
    v2_dac_shadow[9] = 0x3F; v2_dac_shadow[10] = 0x3F; v2_dac_shadow[11] = 0x3F;
    v2_pw_did_save_1450b = false;           // post-loop 14590 tail gated off
    int it = 0;
    while (it++ < max_iters) {
        v2_read_input_12352_iter(shadow);
        if (v2_pw_iter_body(shadow)) break;
    }
    // orig exit path (eip 0x4F1): one more sub_12352 — the edge killer.
    // Post-exit the key is gone, so the latch feed for this call is 0.
    v2_input_snapshot = 0;
    g_last_sub12352_new_keydowns = 0;
    v2_read_input_12352_iter(shadow);
    v2_pw_post_loop(shadow);
    return it;
}

// Atomic flag set when shadow DS is initialized — gates v2_render_callback
// (which runs on render thread) from touching uninitialized shadow.
std::atomic<bool> v2_render_cb_enabled{false};

// sub_100bb (seg000): Render pass 3 + post-flip 3 + frame end. DEAD CODE (0 direct callers).
// In original, this is the tail of the main game loop (loc_1001E). In v2, it's split into
// v2_phase_render3 + v2_phase_post_flip3. The code below is the exact replica for reference.
// Verified with seg000 lines 104-136 (eip 0x00BB..0x012D).
// Forward decl issue prevents calling render functions here; v2 phases handle this.
//
// static void v2_render_pass3_100bb(uint8_t* s) {
//     v2_bg_latch_1DE05(s);                              // 104 call sub_1DE05
//     v2_game_loop_post_render(s);                  // 105-106 call sub_165AA + sub_16661
//     v2_late_sprites_1DD9C(s);                              // 107 call sub_1DD9C
//     v2_dirty_tile_scan_1C8F1(s, 0xFFFE);                     // 108-109 mov ax,FFFEh; call sub_1C8F1
//     v2_glyph_flush_1E0C7(s);                              // 110 call sub_1E0C7
//     v2_page_flip_16775(s);                              // 111 call sub_16775
//     *(uint16_t*)(s + 0x8734) = 0;                 // 112 mov word_30C14, 0
//     v2_audio_tick_108c8(s);                              // 113 call sub_108C8
//     // sub_10350                                   // 114 call sub_10350 (transition)
//     // sub_1086f                                   // 115 call sub_1086F (cmd buffer)
//     if (s[0x91AA] == 1) {                         // 116-118 cmp byte_3168A,1; jnz skip
//         s[0x91AA] = 0;                            //   mov byte_3168A, 0
//         // INT 3 — debug trap, commented           //   int 3
//     }
//     // loc_100F7: level transition logic           // 122-136
//     if ((int16_t)*(uint16_t*)(s+0x25AD) < 0x25    // cmp word_2AA8D, 25h
//         && *(uint16_t*)(s+0x202) != 0) {          // test word_286E2
//         if (s[0x91AB] == 1) {                     // cmp byte_3168B, 1
//             *(uint16_t*)(s+0x334) |= 1;           // or word_28814, 1
//             int16_t ax = (int16_t)*(uint16_t*)(s+0x25AD) - 1;
//             if (ax < 0) ax = 0;
//             *(uint16_t*)(s+0x25C9) = (uint16_t)ax;// mov word_2AAA9, ax
//         }
//     }
// }

// v2 level loader — split into 2 phases matching original call order.
// Phase 1: sub_111b1 (template + level header)
// Phase 2: sub_11204 (tile/graphics chunks)
// Original order in sub_11080: sub_111b1 → sub_111df → sub_12ce4 → sub_117ad → sub_11204
uint16_t v2_current_level = 0xFFFF;

// Mirror orig render_callback (sub_1797b at seg000:0x7999) on SHADOW DS.
// Called from render.cpp render thread at ~60Hz. Does what orig render thread
// does on real_ds: DECs word_3287c (ds:0xA39C) and dispatches palette via
// off_17974[word_303DE]. Makes v2 architecturally match orig's async behavior
// — both have SAME race conditions on ds:0x7EFE so verify hashes converge
// instead of diverging due to orig clearing async while v2 stays static.
void v2_render_callback() {
    if (!v2_render_cb_enabled.load(std::memory_order_acquire)) return;
    uint8_t* s = v2_vm_shadow_ds;
    // Mirror orig sub_1797b (eip 0x7980..0x79A6):
    //   TEST byte_317df, 0xFF; JZ ret  ← gate (palette flip enable)
    //   TEST cs:byte_128A8, 0xFF; JNZ ret  ← skip flag
    //   OUT(0x3C0, 0x33)               ← VGA attribute controller select pixel pan
    //   al = byte_317CE                 ← shadow[0x92EE]
    //   OUT(0x3C0, al)                 ← write pixel pan value
    //   m2c-added: myDrawInfo->myPixelOffset = al / 2
    //   DEC word_3287C
    //   palette dispatch via off_17974[word_303DE]
    if (v2gs(s).pan_gate_b() != 0) {                    // byte_317df at ds:0x92F2 (gate)
        // CRTC pixel pan mirror — update v2 render buffer offset.
        // orig writes to VGA hardware via OUT(0x3C0); m2c port mirrors via
        // myDrawInfo->myPixelOffset. v2 mirrors via myDrawInfo_v2->myPixelOffset
        // so v2 render output also reflects pan adjustment.
        if (myDrawInfo_v2) {
            uint8_t al = v2gs(s).pixel_pan_b();          // byte_317CE at ds:0x92EE
            myDrawInfo_v2->myPixelOffset = al / 2;
        }
    }
    // Match orig sub_1797b: unconditional DEC (wraps at 0 to 0xFFFF). Shadow
    // had a `> 0` guard that caused divergence — orig real wraps freely.
    v2gs(s).vsync_count(v2gs(s).vsync_count() - 1);
    // off_17974[word_303DE]: 0=nullsub_1, 2=sub_10ffc, 4=sub_10fe6.
    // sub_10fe6/sub_10ffc clear shadow[0x7EFE] = 0.
    uint16_t pal_mode = v2gs(s).pal_req();
    // V2_LADDER_TRACE: which palette path serviced this vsync + the 0x75-0x78
    // window of BOTH source buffers (7F02 src / 8202 out) at that moment.
    {
        static int _lt2 = -1;
        if (_lt2 < 0) _lt2 = getenv("V2_LADDER_TRACE") ? 1 : 0;
        if (_lt2 && pal_mode != 0) {
            const uint8_t* p7 = s + DS_PAL_SRC + 0x75 * 3;
            const uint8_t* p8 = s + DS_PAL_OUT + 0x75 * 3;
            fprintf(stderr, "LADDER[f%d] req=%u 7F02:%02X%02X%02X.%02X%02X%02X.%02X%02X%02X.%02X%02X%02X 8202:%02X%02X%02X.%02X%02X%02X.%02X%02X%02X.%02X%02X%02X\n",
                v2_dbg_pre_vm_iter, pal_mode,
                p7[0],p7[1],p7[2],p7[3],p7[4],p7[5],p7[6],p7[7],p7[8],p7[9],p7[10],p7[11],
                p8[0],p8[1],p8[2],p8[3],p8[4],p8[5],p8[6],p8[7],p8[8],p8[9],p8[10],p8[11]);
        }
    }
    if (pal_mode == 4) v2_pal_dac_write_10fe6(s);
    else if (pal_mode == 2) v2_pal_anim_10ffc(s);
    // #87: publish the DAC to the presenter on every dispatch tick — the DOS
    // DAC legitimately changes mid-frame (red full-upload phase vs slot-0
    // burst phase on the level-2 lift); one-snap-per-frame publishing turned
    // that into hard 35 Hz flicker. See v2_publish_dac_palette (v2_render_funcs.cpp).
    if (pal_mode == 2 || pal_mode == 4) v2_publish_dac_palette();
}

// ============================================================================
// V2 Game Loop — replicate pre-VM procedures on shadow DS.
// Most check flags and return immediately. Only active ones modify state.
// ============================================================================


// Mirror orig sub_10138 loc_10151 transition chain (bits 0/1 path):
//   1. word_28814 = 0                (mov word_28814, 0)
//   2. sub_1774f                      (level-exit music dispatch via off_3285A[ds:0x25B9 & 0xFF])
//   3. INC word_2880F                (frame counter)
//   4. sub_14207                      (FULL VM pass)
//   5. JMP sub_11080                  (level loader, never returns to sub_10138)
// Called from:
//   - v2_game_loop_pre_vm buttons&3 path (when transition flag set at frame start)
//   - v2 sub_10138 mirror inside v2_cmd_loop_1086f (when transition flag set during cmd loop)
void v2_run_transition_chain(uint8_t* shadow) {
    // 1. word_28814 = 0  (orig line 2206)
    v2gs(shadow).frame_flags(0);
    // 2. sub_1774f: level-exit music dispatch via off_3285A[ds:0x25B9 & 0xFF]
    v2_music_dispatch(shadow, 0x25B9);
            if (v2_snes_sound_enabled()) v2_snes_snd_level_exit(v2gs(shadow).level());   // UX stage 10: $87F9 by head+6
    // 3. INC word_2880F (ds:0x032F)
    v2gs(shadow).transition((uint16_t)(v2gs(shadow).transition() + 1));
    // 4. sub_14207: full VM pass (with priority object loop)
    v2_vm_pass_14207(shadow);   // extracted exact sweep (live [372]/[376] re-reads)
    // 5. JMP sub_11080: level loader. Loads new level, clears state, runs sub_12345.
    v2_load_level_11080(shadow);
    // Update v2_current_level so FRAME_BEGIN doesn't re-run v2_load_level_11080.
    v2_current_level = v2gs(shadow).level();
}

static void v2_game_loop_pre_vm(uint8_t* shadow, uint16_t ds_val) {
    v2_ui_service(shadow);                  // UX stage 3: menu pause / options / debug tools
    // sub_12352: input processing. Exact replica.
    // ax = 0
    // sub_12352 mirror:
    // - TEST MODE: orig sub_12352 ran in main thread BEFORE PRE_VM signal,
    //   fired V2_PHASE_INPUT_UPDATE → v2_run_input_update already called
    //   v2_read_input_12352_iter on shadow. shadow_28896/8/A is current. Skip here.
    // - V2_ONLY: orig isn't running → no INPUT_UPDATE signal → drive ourselves.
#ifdef V2_ONLY
    v2_input_main_read = true;      // UX stage 8 tails: the lockstep's image points (snapshot / apply) sit on this read only
    v2_read_input_12352_iter(shadow);
    v2_input_main_read = false;
#endif

    // sub_12d72: demo input record/replay tick (extracted, see the helper zone).
    v2_demo_input_12d72(shadow);
    v2_parallax_tick();                     // UX stage 2: autoscroll axes, once per tick

    // Task #104: V2_START_LEVEL=<n> — jump straight to level n (playtest/
    // dev hook). One-shot, a few frames in: does exactly what the game's
    // own transition sites do (op_D3 password verify writes DS_LEVEL_LOAD;
    // sub_102ad arms frame_flags bit 0) — the regular buttons&3 path below
    // then runs v2_run_transition_chain -> sub_11080.
    // V2_VIK_DBG=1: viking-slot forensics for the scene trio bug — every 16
    // frames dump slots 0/2/4/6/8: flags/code_seg/pc/sprite_flags + mode.
    // V2_VIK_DBG=2: the same line EVERY frame (UX stage 1: the walk-in
    // choreography is tuned on the per-tick trajectories of the trio).
    {
        static int vd = -1;
        if (vd < 0) { const char* e = getenv("V2_VIK_DBG"); vd = e ? atoi(e) : 0; }
        // v2_dbg_pre_vm_iter: engine/loop.h
        if (vd && (vd >= 2 || (v2_dbg_pre_vm_iter % 16) == 0)) {
            fprintf(stderr, "VIKDBG f%d SLOTS lvl=%d 25BA=%02X 3C2=%04X vp=(%d,%d) |",
                    v2_dbg_pre_vm_iter, v2gs(shadow).level(), shadow[0x25BA],
                    v2gs(shadow).active_viking(),
                    (int16_t)*(uint16_t*)(shadow + DS_VIEWPORT_X),
                    (int16_t)*(uint16_t*)(shadow + DS_VIEWPORT_X + 2));
            for (uint16_t sl = 0; sl <= (vd >= 3 ? 0xFE : 10); sl += 2) {   // V2_VIK_DBG=3: every slot
                ObjMem o{shadow, sl};
                if (vd >= 3 && o.u16(OBJ_CODE_SEG) == 0 && o.u16(OBJ_FLAGS) == 0) continue;
                fprintf(stderr, " [%d]cs=%04X fl=%04X pc=%04X anim=%04X as=%04X apc=%04X x=%d y=%d",
                        sl, o.u16(OBJ_CODE_SEG), o.u16(OBJ_FLAGS),
                        o.u16(OBJ_PC), o.u16(OBJ_ANIM_IDX), o.u16(OBJ_ANIM_SUB),
                        o.u16(OBJ_ANIM_PC),
                        (int16_t)o.u16(OBJ_X_PREV), (int16_t)o.u16(OBJ_Y_PREV));
                uint16_t ss = o.u16(OBJ_SUB_SLOT);
                if (ss && ss != 0xFFFF) {
                    ObjMem sub{shadow, ss};
                    fprintf(stderr, "{sub=%04X sf=%04X off=%04X strips=%d sx=%d sy=%d}",
                            ss, sub.u16(OBJ_SPRITE_FLAGS), sub.u16(OBJ_SPRITE_OFF),
                            sub.u16(OBJ_STRIP_COUNT),
                            (int16_t)sub.u16(OBJ_SPRITE_X), (int16_t)sub.u16(OBJ_SPRITE_Y));
                }
            }
            fprintf(stderr, "\n");
        }
    }
    {
        static int want = -2;
        if (want == -2) {
            const char* e = getenv("V2_START_LEVEL");
            want = (e && *e) ? atoi(e) : -1;
        }
        // v2_dbg_pre_vm_iter: engine/loop.h
        if (want >= 0 && v2_dbg_pre_vm_iter >= 2) {
            v2gs(shadow).level_load((uint16_t)want);
            // V2_START_PREV=<n>: also fake the CURRENT level so the loader
            // records it as word_2AA8B (prev) — the scene scripts dispatch
            // on prev (the S_8C00 world ladder), this hook lets a jump test
            // any transition edge.
            { const char* pe = getenv("V2_START_PREV");
              if (pe && *pe) {
                  v2gs(shadow).level((uint16_t)atoi(pe));
                  fprintf(stderr, "V2: START_PREV hook -> level=%s\n", pe);
              } }
            v2gs(shadow).frame_flags(v2gs(shadow).frame_flags() | 1);
            fprintf(stderr, "V2: START_LEVEL hook -> level_load=%d (f%d)\n",
                    want, v2_dbg_pre_vm_iter);
            want = -1;
        }
    }
    v2_content_sweep_tick(shadow);   // V2_SPAWN_SWEEP=1: the content smoke's spawn sweep (debug/probes.cpp)
    {
        // debug: V2_TEST_GAMEOVER=<frame> raises the all-dead flag ([334] bit 1,
        // sub_12e16's game-over signal) at that pre-VM frame — drives the real
        // game-over path (password shore 0x25 under the world template) headless
        static int go = -2;
        if (go == -2) { const char* e = getenv("V2_TEST_GAMEOVER"); go = (e && *e) ? atoi(e) : -1; }
        if (go > 0 && v2_dbg_pre_vm_iter == go) {
            v2gs(shadow).frame_flags(v2gs(shadow).frame_flags() | 2);
            fprintf(stderr, "V2: TEST_GAMEOVER hook -> [334] |= 2 (f%d)\n", v2_dbg_pre_vm_iter);
        }
    }

    // sub_102ad: level transition trigger (extracted, see the helper zone).
    v2_transition_kick_102ad(shadow);


    // sub_1041c: password / quit-prompt screen (Start button trigger).
    //
    // Test mode: orig signals V2_PHASE_PW_ENTRY → v2_run_pw_entry, each
    // V2_PHASE_TRANSITION_TEXT iter → v2_run_transition_text_loop, finally
    // V2_PHASE_PW_EXIT → v2_run_pw_exit. All three call v2_pw_pre_loop /
    // v2_pw_iter_body / v2_pw_post_loop helpers — same code as V2_ONLY below.
    //
    // V2_ONLY: no orig running → no signals. v2 must drive the full pw screen
    // itself (trigger check → pre-loop → spin iter body → post-loop). Same
    // helpers, no logic duplication — just structural difference (signal
    // dispatch vs inline spin).
#ifdef V2_ONLY
    if (v2_pw_gate_1041c(shadow))                     // sub_1041c gates (extracted)
    {
        bool need_save = !(v2gs(shadow).pal_shade_r_b() | v2gs(shadow).pal_shade_g_b() | v2gs(shadow).pal_shade_b_b());
        v2_pw_pre_loop(shadow);
        for (int safety = 10000; safety > 0; safety--) {
            if (need_quit) break;                 // Ctrl-C / SIGTERM exits dialog
            if (v2_pw_iter_body(shadow)) break;
            v2_do_render();
            v2_tick_sleep();  // stage 6.3: single pacing source
        }
        v2_pw_post_loop(shadow);
        if (need_save) {
            // sub_14590 (only from loc_10469 path)
            v2_cc_v2_hit(CC_14590);   // M1 wave-2 (#65) — pw-path copy
            v2gs(shadow).pal_shade_r_b(0); v2gs(shadow).pal_shade_g_b(0); v2gs(shadow).pal_shade_b_b(0);
            v2gs(shadow).pal_flags_b(v2gs(shadow).pal_flags_b() & (0xFE));
            if (v2gs(shadow).pal_flags_b() == 0)
                v2gs(shadow).pal_src_ptr(DS_PAL_SRC);
            { static int _lr=-1; if(_lr<0) _lr=getenv("V2_LADDER_TRACE")?1:0;
              if(_lr){ fprintf(stderr, "LADDER[f%d] req4-set @site4\n", v2_dbg_pre_vm_iter);} }
            v2gs(shadow).pal_req(4);
            v2_pal_correct_10e99(shadow);
        }
    }
#endif

    // sub_10138: check word_28814 (DS:0x0334) for button presses.
    // bit 4 (mask 0x4): viking switch screen — blocking loop loc_10169.
    //   Test mode: handled by V2_PHASE_VIKING_SWITCH_LOOP barrier (orig signals
    //                 per-iter from seg000 loc_10169, v2_run_viking_switch_loop runs
    //                 same iter on shadow). pre_vm does NOTHING here — if shadow has
    //                 bit 4 but real doesn't, that's a divergence to surface for fix.
    //   V2_ONLY: orig not running → no signal. pre_vm currently does nothing for bit 4;
    //            V2_ONLY viking switch support is a separate task (#108 family).
    // bit 1 (mask 0x1): transition: clear buttons, sub_1774f, INC, sub_14207, sub_11080.
    // bit 2 (mask 0x2): set word_2AAA9=0x25, then bit 1 path.
    // No bits set → RETN.
    {
        uint16_t buttons = v2gs(shadow).frame_flags();
        if (buttons & 2) {
            // bit 2: set word_2AAA9=0x25, then fall through to bit 1 processing.
            v2gs(shadow).level_load(0x25); // word_2AAA9
            // fall through
        }
        // Check bit 1 (also reached by bit 2 fall-through):
        if ((buttons & 3) && !(buttons & 4)) {
            { static int _vt = 0;
              if (++_vt <= 10)
                fprintf(stderr, "V2-TRANS-ENTRY[%d]: pre=%d post=%d rec=%d buttons=%04X cur_lv=%04X next_lv=%04X\n",
                    _vt, v2_dbg_pre_vm_iter, v2_dbg_post_vm_iter, v2_orig_post_vm_frame, buttons,
                    v2gs(shadow).level(), v2gs(shadow).level_load());
            }
            // Original: clear buttons, sub_1774f, INC word_2880F, sub_14207, JMP sub_11080.
            v2gs(shadow).frame_flags(0);
            // sub_1774f: level-exit music dispatch via off_3285A[ds:0x25B9 & 0xFF].
            // Same dispatch as sub_17749 but reads ds:0x25B9 (current level's exit_sound)
            // instead of ds:0x25B7. Typically case 2 (fade) here; sub_11080 will reload
            // the new level's track via sub_17749 with new ds:0x25B7.
            v2_music_dispatch(shadow, 0x25B9);
            if (v2_snes_sound_enabled()) v2_snes_snd_level_exit(v2gs(shadow).level());   // UX stage 10: $87F9 by head+6
            v2gs(shadow).transition((uint16_t)(v2gs(shadow).transition() + 1)); // INC word_2880F
            // sub_14207: full VM pass (with priority object loop)
            // TRANSITION VERIFY: compare sub-sprite Y before VM, after VM, after sub_11080
            {   // Wider verify: check ALL sub-sprite Y range (0x74D..0x84D) + page copies
                auto _tv = [&](const char* label) {
                    if (!v2_vm_real_ds_ptr) return;
                    v2_judge_add(V2_JS_TRANSITION);
                    uint8_t* r = v2_vm_real_ds_ptr;
                    int dc = 0;
                    for (uint16_t off = OBJ_SPRITE_Y; off < OBJ_SPRITE_OFF && dc < 10; off += 2) {
                        uint16_t rv = *(uint16_t*)(r + off), sv = *(uint16_t*)(shadow + off);
                        if (rv != sv) {
                            if (dc == 0) fprintf(stderr, "V2-TRANSITION[%s] level=%04X diffs:\n", label, v2gs(shadow).level());
                            fprintf(stderr, "  0x%04X: orig=%04X v2=%04X\n", off, rv, sv);
                            dc++;
                        }
                    }
                    if (dc == 0) fprintf(stderr, "V2-TRANSITION[%s]: sub-sprite Y MATCH\n", label);
                    else {
                        fprintf(stderr, "V2-TRANSITION[%s]: %d diffs total\n", label, dc);
                        // Also dump full DS diff around sub-sprite area for analysis
                        fprintf(stderr, "  Full DS diff (first 20 mismatches):\n");
                        int fc = 0;
                        for (uint32_t i = 0; i < 0x10000 && fc < 20; i += 2) {
                            uint16_t rv2 = *(uint16_t*)(r + i), sv2 = *(uint16_t*)(shadow + i);
                            if (rv2 != sv2) {
                                fprintf(stderr, "    DS[%04X]: orig=%04X v2=%04X\n", (uint16_t)i, rv2, sv2);
                                fc++;
                            }
                        }
                        fflush(stderr);
                        // Continue instead of exit — transition diffs expected
                    }
                    fflush(stderr);
                };
                _tv("before-VM");
            v2_vm_pass_14207(shadow);   // extracted exact sweep (live [372]/[376] re-reads)
            // Exact original flow: sub_10138 → VM(old level) → JMP sub_11080 → JMP sub_12345
            // → RETN(0x002D) → sub_11ba5..sub_1673c → sub_14207(VM on new level).
            // v2 replicates: v2_load_level_11080 loads new level, sub_12345 clears input.
            // V2_PHASE_VM will run VM on new level (frame_active stays true).
            // sub_11ba5..sub_1673c: mostly NOPs for v2 (pause, resource loading, sound).
            _tv("after-VM");
            v2_load_level_11080(shadow);
            _tv("after-11080");
            if (v2_vm_real_ds_ptr) {
                fprintf(stderr, "V2-TRANSITION: table_end after-11080: shadow=%04X orig=%04X\n",
                    v2gs(shadow).obj_count(), *(uint16_t*)(v2_vm_real_ds_ptr + DS_OBJ_COUNT));
            }
            } // end TRANSITION VERIFY block
            // sub_12345 equivalent already done inside v2_load_level_11080 (clears 0x03B6, 0x03B8).
            // Update v2_current_level so FRAME_BEGIN doesn't re-run v2_load_level_11080.
            v2_current_level = v2gs(shadow).level();
            // Original: JMP sub_11080 = tail call. Remaining pre_vm funcs (sub_11ba5,
            // sub_12e79, sub_10813, sub_1673c) do NOT run on transition frame.
            // BUT v2 needs sub_1673c for scroll tracking on new level.
            // Solution: skip sub_10813 (blink, has sub_1086f with extra page flips)
            // but continue to sub_1673c. Use flag to skip sub_10813 block.
            // NOTE: Orig JMP sub_11080 is tail call — remaining pre_vm funcs don't run.
            // But v2 continues to sub_1673c (scroll tracking needed for new level).
            // sub_10813 (blink) may run with extra page flips — accepted for now.
            // Original flow: sub_10138 bit 1 does JMP sub_11080 (tail call).
            // sub_11080 → sub_115d2 → sub_10f5d → JMP sub_12345 → RETN.
            // RETN goes back to CALLER of sub_10138 (game loop at eip 0x002D).
            // This means sub_11ba5..sub_1673c and sub_10813 do NOT run on transition frame.
            // v2 must return from pre_vm after sub_11080 to match.
            // BUT: orig game loop restarts at loc_1001e on next frame, running sub_12352..sub_1673c
            // on the new level. v2's next frame FRAME_BEGIN will do the same.
            // Critical: sub_1673c must run on new level for scroll tracking.
            // Do sub_1673c here, then return to skip remaining pre_vm (sub_10813 etc).
            v2_scroll_spawn_tracker_1673c(shadow);   // CALL sub_1673C (extracted, unit 150)
            v2_coop_spawn_trackers(shadow);          // UX stage 8 step 2: the extra cameras' scans (inert with one player)
        }
    }

    // sub_11ba5: pause handler.
    //   Test mode: handled by V2_PHASE_PAUSE_LOOP barrier (orig signals from
    //                 seg000 sub_11ba5, v2_run_pause_loop runs same iter on shadow).
    //                 pre_vm does NOTHING here.
    //   V2_ONLY: orig not running → no signal. v2 drives full pause loop itself
    //            via v2_run_pause_entry + spin v2_run_pause_loop until exit.
#ifdef V2_ONLY
    if ((v2gs(shadow).level_flags_b() & 1) && (v2gs(shadow).input_edges() & 0x2000)) {
        // Mirror orig sub_11ba5 entry: clear bit, plays pause SFX, init state, render block.
        v2gs(shadow).frame_flags(v2gs(shadow).frame_flags() & (0xFFFB));       // clear word_28814 bit 4 (analog viking switch)
        v2_run_pause_entry(shadow);
        // Mirror orig sub_11ba5 loc_11c1f loop: continue while CF clear (no cbb_exit
        // and no transition+ESC). v2_run_pause_loop_iter_exit returns true on exit
        // matching orig's CF semantics.
        for (int safety = 10000; safety > 0; safety--) {
            if (need_quit) break;                       // Ctrl-C / SIGTERM exits pause
            if (v2_run_pause_loop_iter_exit(shadow)) break;
            v2_do_render();
            v2_tick_sleep();  // stage 6.3: single pacing source
        }
    }
#endif

    // sub_12e79 → sub_12e84: viking cycling (extracted, wave B3c-II).
    if (g_v2_coop_players > 1) v2_coop_cycle(shadow);      // UX stage 8: cycling per player, held vikings skipped
    else v2_viking_cycle_12e79(shadow);
#ifdef V2_ONLY
    if (v2_viking_keys_on()) v2_viking_select(shadow);     // 2026-10-06: KEYS 1/2/3 — direct selection (an option, off by default)
#endif

    // sub_10813 -> loc_107A2: viking blink (extracted: v2_viking_blink_10813, K4).
    v2_viking_blink_10813(shadow);
    v2_coop_blink(shadow);                   // UX stage 8 tails: the switch blink of players 2..3 (inert with one player)

    // NOTE: sub_1086f (command buffer dispatch) runs ONLY at orig eip 0x00E7
    // (POST_FLIP3 phase) — its mirror lives in v2_phase_post_flip3. A pre_vm
    // copy once double-advanced the cmd read pointer (shadow [334]|=4 ahead of
    // real, premature 0x96AE text writes) and was removed.

    // sub_1673c: tile scroll management + object spawn/despawn (extracted).
    v2_scroll_spawn_tracker_1673c(shadow);   // CALL sub_1673C (extracted, unit 150)
    v2_coop_spawn_trackers(shadow);          // UX stage 8 step 2: the extra cameras' scans (inert with one player)
}
// Counters incremented at v2 phase entries to disambiguate iter timing.
int v2_dbg_pre_vm_iter = 0;
int v2_dbg_post_vm_iter = 0;
// The world generation (engine/loop.h): bumped on the game thread wherever the world is rebuilt
// wholesale — a level load (sub_11080 mirror, after the fade-out of the old world; a transition,
// a death restart of the same level number, the password / debug / START_LEVEL jumps all pass
// there), a state image (debug LOAD, the lockstep's images), a rewind step. The presenter's
// history across flips (the camera's frame ring, the presentation camera, the object motion
// history, the sub-frame pairing) holds within one generation only: the camera and the
// objects of a new world did not travel from where the old world left them.
uint32_t v2_world_gen = 0;
// Set true ONLY while inside v2_phase_post_vm (NOT when game_loop_post_vm is called
// from sub_11080 transition path or v2_run_animation_vm init). Used to gate
// check_hash so it doesn't compare against stale snapshot during level init.
bool v2_in_phase_post_vm = false;

// #88: v2_game_loop_post_vm is ALSO the SF1 body of the transition render
// (v2_level_init_render_115d2, mirroring orig sub_115d2). On that path the
// MAIN_AFTER_* phase snaps must NOT be compared: orig takes those snaps only
// on the MAIN-loop pass (seg000 eips 0x3C..0x48), so a transition-path
// compare pairs v2's post-transition state against the frame-head snaps of
// a DIFFERENT execution point — a structural mispair, not a real divergence
// (repro: synthetic mid-frame RETURN, op_0F sets [334]|=1, v2 runs the
// transition chain inside the first PRE_SUB_1086F signal while orig runs
// its own transition only after dispatching that cmd; both worlds converge
// the same frame). The transition path keeps its OWN paired T_SF* snap
// series inside v2_level_init_render_115d2 — coverage is unchanged there.
// (the flag itself is defined near the top of this file)
void v2_game_loop_post_vm(uint8_t* shadow) {
    // sub_1386b: backup X/Y + apply velocity to positions
    v2_apply_velocity_1386b(shadow);
    if (!v2_in_115d2_transition_render) {
    v2_postvm_check_hash(shadow, "after-sub_1386b", 0);
    v2_compare_phase_snap(V2_PSNAP_MAIN_AFTER_1386B, "v2_game_loop_post_vm after-sub_1386b");
    }

    // sub_1625d: ground detection + position snapping for objects with flag 0x2000
    // NOTE: original order is sub_1386b → sub_1625d → sub_15546 (verified seg000 lines 3958-3960)
    // Matches original flow exactly: loc_16260 → loc_162c4/loc_162d3/loc_162e0 → loc_1636d
    v2_ground_snap_1625d(shadow);
    if (!v2_in_115d2_transition_render) {
    v2_postvm_check_hash(shadow, "after-sub_1625d", 1);
    v2_compare_phase_snap(V2_PSNAP_MAIN_AFTER_1625D, "v2_game_loop_post_vm after-sub_1625d");
    }

    // sub_15546: clear collision result fields + run collision detection VM (sub_15569)
    // NOTE: runs AFTER sub_1625d (verified seg000 line 3960, eip 0x15DE)
    v2_clear_coll_run_vm_15546(shadow);
#ifndef V2_ONLY
    v2_judge_fault("15546", shadow);         // V2_JUDGE_FAULT: the judge's own test (tests/judge_alive.sh)
#endif
    if (!v2_in_115d2_transition_render) {
    v2_postvm_check_hash(shadow, "after-sub_15546", 2);
    v2_vm_verify_collision(shadow);
    v2_compare_phase_snap(V2_PSNAP_MAIN_AFTER_15546, "v2_game_loop_post_vm after-sub_15546");
    }

    // sub_13916: collision resolution — process objects with active collision state
    v2_collision_resolve_13916(shadow);
    if (!v2_in_115d2_transition_render) {
    v2_postvm_check_hash(shadow, "after-sub_13916", 3);
    v2_compare_phase_snap(V2_PSNAP_MAIN_AFTER_13916, "v2_game_loop_post_vm after-sub_13916");
    }

    // sub_1064b: camera follow
    v2_camera_follow_1064b(shadow);
    v2_coop_cameras(shadow);                 // UX stage 8 step 2: the cameras of players 2..3 (inert with one player)
    if (!v2_in_115d2_transition_render) {
    v2_postvm_check_hash(shadow, "after-sub_1064b", 4);
    v2_compare_phase_snap(V2_PSNAP_MAIN_AFTER_1064B, "v2_game_loop_post_vm after-sub_1064b");
    }

    // NOTE: original eip order after sub_1064b (0x0048):
    //   [POST_VM signal at line 1959]
    //   sub_12fc6 (eip 0x004B) — moved to v2_phase_render1
    //   sub_10130 (eip 0x004E) — moved to v2_phase_render1
    // These run AFTER POST_VM compare in the original too.
}

// Post-RENDER game loop — runs AFTER render (eip 0x0056..0x005C).
// sub_165aa, sub_16661, sub_1406d.
void v2_game_loop_post_render(uint8_t* shadow, bool include_anim_queue) {
    // include_anim_queue: orig blocks 4 and 6 call sub_165aa+sub_16661+sub_1406d;
    // orig block 8 (render3, eips 0xBB-0xD8) calls only sub_165aa+sub_16661 (no
    // sub_1406d). Pass false from v2_phase_render3 to match orig block 8 exactly.
    v2_page_rotate_165aa(shadow);
    v2_scroll_tracker_16661(shadow);                   // CALL sub_16661 (extracted, unit 149)

    // sub_1406d: animation queue processing (extracted, unit 151).
    // SKIP if include_anim_queue=false (orig block 8 doesn't call sub_1406d).
    if (!include_anim_queue) return;
    v2_anim_queue_1406d(shadow);                       // CALL sub_1406D
}

// sub_10e85: segment para-advance — es += (di >> 4) + 1, di = 0 (register-pure,
// no DS writes). v2's loaders address linearly (64K-wrap canon), so the only
// battle mirror is this formula; the unit diffs it against the oracle's ES-out.
static bool v2_pw_exit_check_105cb(uint8_t* shadow, uint16_t* out_ax);
int v2_fntest_call_105cb(uint8_t* shadow, uint16_t* out_ax) {
    return v2_pw_exit_check_105cb(shadow, out_ax) ? 1 : 0;
}

int v2_fntest_call_pw_gate(const uint8_t* shadow) {
    return v2_pw_gate_1041c(shadow) ? 1 : 0;
}

// ============================================================================
// Main entry point — parallel to sub_14207
// Called each frame from the game loop.
// ============================================================================

// Exact replica of original main loop order:
//   PRE-VM: sub_12352..sub_10813(+sub_1086f)..sub_1673c
//   VM:     sub_14207
//   POST-VM: sub_1386b..sub_1064b, sub_12fc6, sub_10130
//   RENDER: sub_1DE05
//   POST-RENDER: sub_165aa, sub_16661, sub_1406d, sub_1DD9C, sub_1C8F1
//   UI: sub_1E0C7
//   PAGE FLIP: sub_16775
void v2_run_animation_vm(uint16_t ds_val) {
    if (!v2_m2c_base || !myDrawInfo_v2) return;
#ifdef V2_RENDER_FROM_SHADOW
    v2_vm_in_frame = true;
#endif

    v2_vm_init_table();

    uint8_t* ds = v2_m2c_base + ((uint32_t)ds_val << 4);

    // Reset per-frame shadow state from current game state
    v2_vm_reset_frame_state(ds);
    v2_current_ds_val = ds_val;

    // One-time startup: load ds_static.bin + sub_12948..sub_108b8.
    v2_startup(v2_vm_shadow_ds);

    // Level change detection: if level changed, run full v2 init.
    // Original: sub_10138 → sub_11080 when level transition happens.
    {
        uint16_t cur_level = *(uint16_t*)(v2_vm_shadow_ds + 0x25C9);
        if (cur_level != v2_current_level) {
            printf("V2: level change %d → %d, running v2_load_level_11080\n",
                   v2_current_level, cur_level);
            v2_load_level_11080(v2_vm_shadow_ds);
            // Mirror orig seg000.cpp:1934 eip 0x18 (right after CALL sub_11080):
            //   MOV word_3287C, 1   ; arms vsync counter for first main-loop iteration
            // Without this, shadow[0xA39C]=0 (last sub_10130 in fade-in DECd it) while
            // real[0xA39C]=1 → 1-byte verify diff at frame 1.
            v2gs(v2_vm_shadow_ds).vsync_count(1);
            v2_current_level = cur_level;
#ifdef V2_RENDER_FROM_SHADOW
            v2_vm_in_frame = false;
#endif
            return;
        }
    }

    // ====== PRE-VM (eip 0x001E..0x0036) ======
    v2_game_loop_pre_vm(v2_vm_shadow_ds, ds_val);
    // sub_10813 + sub_1086f are inside v2_game_loop_pre_vm
    // sub_1086f calls v2_do_render_and_swap for inter-command render

    // ====== VM (eip 0x0039) ======
    // Re-read ds:0x372 each iteration — VM opcode 0x14 creates objects
    for (uint16_t si = 0; si < v2gs(v2_vm_shadow_ds).obj_count(); si += 2) {
        v2_vm_execute_object(v2_vm_shadow_ds, si);
    }

    // ====== POST-VM (eip 0x003C..0x004E) ======
    v2_game_loop_post_vm(v2_vm_shadow_ds);
    // sub_12fc6 (resource tick) — NOP for v2
    v2_vsync_wait_10130(v2_vm_shadow_ds); // sub_10130: VGA vsync wait

    // POST-VM DS scan: catch divergences created by VM phase that PRE-VM-CMP misses
    // (when divergence resolved by next pre-vm boundary — e.g., POST-FLIP1 hash mismatches)
    if (v2_vm_real_ds_ptr) {
        static int _pvf = 0; _pvf++;
        {
            int pvm_diffs = 0;
            for (uint32_t i = 0; i < 0x10000 && pvm_diffs < 10; i += 2) {
                uint16_t rv = *(uint16_t*)(v2_vm_real_ds_ptr + i);
                uint16_t sv = *(uint16_t*)(v2_vm_shadow_ds + i);
                if (rv != sv) {
                    if (v2_ds_hash_skip(i)) continue;
                    if (pvm_diffs == 0)
                        fprintf(stderr, "POSTVM-CMP[f%d]: DS DIFFS:\n", _pvf);
                    fprintf(stderr, "  0x%04X: real=%04X v2=%04X\n", (uint16_t)i, rv, sv);
                    pvm_diffs++;
                }
            }
        }
    }

    // ====== RENDER (eip 0x0051..0x0056) ======
    // Original: CALLF sub_1DE05 (seg003 dirty rect update for sprite erase).
    // V2 architecture: single-buffer + immediate v2_page_flip_16775 swap per pass causes
    // flicker if intermediate sub_1DE05 erase happens. Orig avoids this via 3-page
    // VGA + CRTC page-flip (each pass renders to different page, display switches
    // on vsync). v2 doesn't replicate page-flip → cannot literally mirror per-pass
    // dirty-rect erase. v2 uses full-frame redraw (v2_draw_tiles) for tile-based
    // levels and chunk_bg restore for intro/menu — semantic equivalent of orig effect.
    // sub_1de05_dirty_update_position(NULL); // seg003 — semantic-equivalent below
    v2_do_render();

    // ====== POST-RENDER (eip 0x0056..0x006C) ======
    v2_game_loop_post_render(v2_vm_shadow_ds);
    // CALLF sub_1DD9C (seg003 sprite rendering to VGA)
    // sub_1dd9c_main_render_loop_with_state(_state); // seg003 — commented for v2
    // CALLF sub_1C8F1 (seg003 flagged/door tile rendering) — v2 equivalent:
    // sub_1c8f1_door_rendering_with_state(_state); // seg003 — commented for v2
    v2_dirty_tile_scan_1C8F1(v2_vm_shadow_ds, 0xFFFE); v2_draw_flagged_tiles(v2_current_ds_val);
    // CALLF sub_1E0C7 (seg003 UI glyph rendering)
    v2_glyph_flush_1E0C7(v2_vm_shadow_ds);
    v2_draw_ui(v2_current_ds_val);

    // ====== PAGE FLIP 1 (eip 0x0071) ======
    v2_page_flip_16775(v2_vm_shadow_ds);

    // ====== POST-FLIP 1 (eip 0x0074..0x00B8) — game logic between render passes ======
    // sub_12e16: viking death check (extracted, wave B3c-II).
    {
        uint8_t* s = v2_vm_shadow_ds;
        v2_viking_death_next_12e16(s);
        v2_coop_death(s);                   // UX stage 8: the other players' dead vikings (inert with one player)

        // sub_15530: collision detection pass 2 (ds:0x390 = 0xFFFF)
        v2_coll_sweep_15530(s);

        // sub_10704: apply pending scroll, step 1 — reads scroll amounts from ds:0x3D8-0x3DE,
        // looks up pixel amount from ds:[si*2+0x2B82], calls scroll functions.
        // sub_17496/sub_1746c/loc_174E9/loc_174BF: clamp viewport + update scroll state.
        // DS writes: ds:0x44/0x46, ds:0x257F/0x2581, ds:0x34E/0x350
        // VGA OUT: CRTC start address (0x3D4) — commented for v2
        {
            // sub_10704 (eip 0x007A): consolidated into v2_scroll_step1_10704
            // (v2_scroll_apply + v2_scroll_left_17496 mover family; lambdas removed).
            // No VGA OUT in the movers — CRTC programming is in sub_16775.
            v2_scroll_step1_10704(s);
        }

        // sub_12fcb (eip 0x007D): per-object sub-sprite position update, delta
        // type 1 (bx=2 → sub_122c0). Consolidated into v2_subsprite_walk_12fcb (exact
        // delta fns + object DO-WHILE + slot DO-WHILE).
        // sub_12fc6(bx=0) is already called in POST-VM (v2_game_loop_post_vm).
        v2_subsprite_walk_12fcb(s);
        // sub_12d2c: invincibility/flash timer (called from eip 0x0080)
        v2_flash_timers_12d2c(s);   // extracted (unit 69) — was an inline copy

        // ====== PASS 2: RENDER 2 + POST-RENDER 2 (eip 0x0086..0x00A6) ======
        // CALLF sub_1DE05 (eip 0x0086)
        v2_bg_latch_1DE05(s);
        // sub_165aa + sub_16661 + sub_1406d (eip 0x008B..0x0091)
        v2_game_loop_post_render(s);
        // CALLF sub_1DD9C (eip 0x0094)
        v2_late_sprites_1DD9C(s);
        // sub_1C8F1 (eip 0x0099) — flagged tiles
        v2_dirty_tile_scan_1C8F1(v2_vm_shadow_ds, 0xFFFE); v2_draw_flagged_tiles(v2_current_ds_val);
        // sub_1E0C7 (eip 0x00A1) — UI
        v2_glyph_flush_1E0C7(v2_vm_shadow_ds);
        v2_draw_ui(v2_current_ds_val);
        // sub_16775 (eip 0x00A6) — page flip 2
        v2_page_flip_16775(s);

        // ====== POST-FLIP 2 (eip 0x00A9..0x00B8) ======
        // sub_10753 (eip 0x00A9): scroll clamp 2 — consolidated into
        // v2_scroll_step2_10753 (v2_scroll_apply, table 0x2B80; lambdas removed).
        v2_scroll_step2_10753(s);

        // sub_13c0c (eip 0x00AC): viewport bounds update + object visibility
        // marking. Consolidated: was the second correct inline copy while
        // v2_despawn_bounds_13c0c itself was dead code with a Y-clamp bug. Single
        // implementation now, covered by FNSELFTEST.
        v2_despawn_bounds_13c0c(s);

        // sub_12fd0(bx=4): sub-sprite update, delta type 2 (eip 0x00AF) —
        // consolidated into v2_subsprite_walk_12fd0.
        v2_subsprite_walk_12fd0(s);

        // sub_11792: per-frame HUD update — 120ff → 12199 → loc_1205B →
        // 11b0b behind the [25CF]&1 && level!=0x2C gate. №56: the former
        // inline copy here (4th one) skipped the CALL sub_120d1 inside the
        // 12199 loop — orig calls it after every item sync (3 prev-selector
        // writes + 6 renders + the DI clobber the loop inherits).
        v2_hud_update_11792(s);

        // sub_101be (eip 0x00D8): palette cycling — per-slot timer decrement +
        // rotation of the 3-byte entries in BOTH ds:0x8202 and ds:0x7F02.
        // №57: the former inline lambda kept the displaced entry on the C++
        // stack — orig sub_10255/sub_1020f save it in DS (word_309E4 +
        // byte_309E6 = ds:0x8504-0x8506). The extracted mirror does.
        v2_pal_ui_cycle_101be(s);

        // word_30C14 = 0 (eip 0x00DB — end of frame marker)
        v2gs(s).counter_8734(0);

        // sub_108c8: sound crossfade management (eip 0x00E1). Exact replica.
        // ds:0x302 (word_287E2) & ds:0x304 (word_287E4) bit 15 → skip.
        {
            if (!((v2gs(s).music_mute() & v2gs(s).sfx_mute()) & 0x8000)) {
                // Part 1: crossfade check (byte_31684 ds:0x91A4 = ALT, byte_3166B ds:0x918B = S)
                // Orig (eip 0x8DF): CMP byte_3166B, 1; JNZ loc_10935 (skip XOR if !=1).
                // i.e. XOR fires ONLY when byte_3166B == 1. Previous inline had inverted
                // branch — toggled DS[0x304] every frame when no key pressed → diverged.
                V2_WRITE_91A4_SHAD(sdl_spec_get(DS_KEY_ALT), "v2:run_anim_vm:sub_108c8");
                v2gs(s).spec_key_s_b(sdl_spec_get(0x918B));  // SDL S — exact orig INT9
                if (v2gs(s).key_alt_b() == 1 && v2gs(s).spec_key_s_b() == 1) {
                    v2gs(s).spec_key_s_b(0);   // byte_3166B = 0
                    v2gs(s).sfx_mute_lobref() ^= 1;   // word_287E4 ^= 1
                    if (v2_snes_sound_enabled()) v2_snes_snd_set_sfx_on(v2gs(s).sfx_mute() == 0);   // UX stage 10: $0304 mirror
                    if (v2gs(s).sfx_mute_lobref() & 1) {
                        // Toggle set → stop sounds on channel si=2..8
                        for (uint16_t si_s = 2; (int16_t)si_s < 0x0A; si_s += 2) {
                            uint16_t h = (uint16_t)(si_s - 0x66F4);
                            if (*(uint16_t*)(s + h) != 0xFFFF) {
                                // sub_1C79F + sub_1C769 — AIL stop/release, skipped
                                *(uint16_t*)(s + h) = 0xFFFF;
                                *(uint16_t*)(s + (uint16_t)(si_s - 0x66EA)) = 0xFFFF;
                            }
                        }
                    }
                }
                // Part 2: music channel toggle (byte_3167E ds:0x919E)
                v2gs(s).spec_key_m_b(sdl_spec_get(0x919E));  // SDL M — exact orig INT9
                if (v2gs(s).spec_key_m_b() == 1) {
                    v2gs(s).spec_key_m_b(0);   // byte_3167E = 0
                    v2gs(s).music_mute_lobref() ^= 1;   // word_287E2 ^= 1
                    if (v2_snes_sound_enabled()) v2_snes_snd_set_music_on(v2gs(s).music_mute() == 0);   // UX stage 10: $0302 mirror
                    if (!(v2gs(s).music_mute_lobref() & 1)) {
                        // sub_176bd(si=0, ax=0, bx=ds:0x2E6B) — AIL play, skipped
                    } else if (!(v2gs(s).music_mute() & 0x8000)) {
                        // Stop channel 0 sounds (si=0 only)
                        uint16_t h = (uint16_t)(0 - 0x66F4);
                        if (*(uint16_t*)(s + h) != 0xFFFF) {
                            *(uint16_t*)(s + h) = 0xFFFF;
                            *(uint16_t*)(s + (uint16_t)(0 - 0x66EA)) = 0xFFFF;
                        }
                    }
                }
            }
        }

        // sub_10350: level transition check (eip 0x00E4). Exact replica.
        if (v2gs(s).cmd_write() == 0) {
            bool trigger = false;
            // Frame-frozen snap mirror (see seg000.cpp sub_10350 notes).
            v2gs(s).key_f10_b(sdl_spec_get(DS_KEY_F10));  // F10
            V2_WRITE_91A4_SHAD(sdl_spec_get(DS_KEY_ALT), "v2:run_anim_vm:sub_10350");
            v2gs(s).key_x_b(sdl_spec_get(DS_KEY_X));  // X
            v2gs(s).key_q_b(sdl_spec_get(DS_KEY_Q));  // Q
            if (v2gs(s).key_f10_b() == 1) trigger = true;
            else if (v2gs(s).key_alt_b() == 1) {
                if (v2gs(s).key_x_b() == 1 || v2gs(s).key_q_b() == 1) trigger = true;
            }
            if (trigger) {
                if (v2gs(s).game_mode_ac() == 0x8000 || (v2gs(s).level_flags_b() & 8)) {
                    // 037C / 0386 JMP loc_10e35: the quit to DOS, NOT a level reload — the chain (the
                    // archive close, sub_1686f, sub_1292f, the exit) is listed at v2_quit_to_dos_10e35.
                    v2_quit_to_dos_10e35(s);
                } else {
                    // Normal quit prompt (orig loc_10389 tail, seg000 3411-3438):
                    // DAC color 3 = black, [303EB]/[303ED] = 0, then the shade
                    // check picks the need_save path: shade==0 -> loc_103b7
                    //   (sub_1450b(4,4,4) + sub_103ca + tail JMP sub_14590),
                    // shade!=0 -> plain JMP sub_103ca. All of that lives in
                    // v2_pw_pre_loop/iter/post_loop — the same helpers the
                    // V2_PHASE_PW_* barriers and the pre_vm V2_ONLY path use
                    // (#73: this branch was an old inline copy with a cap=1
                    // blocking loop, an invented sub_1450b(5,0x10,0xF) call, a
                    // wrong sub_14590 mirror and a direct sub_11080 call).
                    bool need_save = !(v2gs(s).pal_shade_r_b() | v2gs(s).pal_shade_g_b() | v2gs(s).pal_shade_b_b());
                    v2_pw_pre_loop(s);
                    for (int safety = 100000; safety > 0; safety--) {
                        if (need_quit) break;
                        if (v2_pw_iter_body(s)) break;
                        v2_do_render();
#ifdef V2_ONLY
                        v2_tick_sleep();  // stage 6.3: single pacing source
#endif
                    }
                    v2_pw_post_loop(s);
                    if (need_save) {
                        // tail JMP sub_14590 (orig loc_103b7 eip 0x3C6)
                        v2_cc_v2_hit(CC_14590);
                        v2gs(s).pal_shade_r_b(0); v2gs(s).pal_shade_g_b(0); v2gs(s).pal_shade_b_b(0);
                        v2gs(s).pal_flags_b(v2gs(s).pal_flags_b() & (0xFE));
                        if (v2gs(s).pal_flags_b() == 0)
                            v2gs(s).pal_src_ptr(DS_PAL_SRC);
                        { static int _lr=-1; if(_lr<0) _lr=getenv("V2_LADDER_TRACE")?1:0;
                          if(_lr){ fprintf(stderr, "LADDER[f%d] req4-set @site5\n", v2_dbg_pre_vm_iter);} }
                        v2gs(s).pal_req(4);
                        v2_pal_correct_10e99(s);            // JMP sub_10E99 tail
                    }
                    // orig sub_103ca quit-path epilogue: TEST word_28814, 2 →
                    // JMP loc_10e35 (DOS quit) when the prompt ended with "End
                    // game" (or no input → the [334]|=2 default).
                    if (v2gs(s).frame_flags() & 2) v2_quit_to_dos_10e35(s);   // 0418 JMP loc_10e35: the quit to DOS
                }
            }
        }
    }

    // ====== Verify ======
    // v2_vm_verify_game_loop called from seg000 AFTER original VM (line 1918) — correct timing.
    v2_vm_verify_object_consistency(v2_vm_shadow_ds);
    v2_vm_verify_page_state(v2_vm_shadow_ds);
    v2_vm_verify_object_refs(v2_vm_shadow_ds);

    // NOTE (task #19): do NOT clear v2_vm_in_frame here. This function was
    // once the monolithic per-frame path (drew inside itself, so closing the
    // window at its exit was correct — 840ad4e); after the phase split it runs
    // as the VM phase, and clearing here shut the gate BEFORE the render
    // phases — v2_draw_tiles/sprites never executed and v2_render_buf stayed
    // frozen on the first transitional frame (the A2 "starfield" divergence).
    // The frame window now closes only in v2_phase_frame_end; the level-
    // transition early-out above keeps its own clear (that frame legitimately
    // skips the normal render, matching orig).
}

// ============================================================================
// Phase-based game loop: each phase called from seg000 at matching eip.
// This ensures ds:0x92F9 etc. are in sync with the original at every point.
// ============================================================================
// v2_frame_active declared earlier (before v2_game_loop_pre_vm which uses it)

void v2_phase_frame_begin(uint16_t ds_val) {
    if (!v2_m2c_base || !myDrawInfo_v2) return;
    (void)ds_val;
#ifndef V2_ONLY
    v2_judge_fault("frame", v2_vm_shadow_ds);   // V2_JUDGE_FAULT: the judge's own test (tests/judge_alive.sh)
#endif
    // (VI.1) generic HW-watchpoint channel: V2_WP_DS=<hex-offset> arms the
    // REAL DS byte once (writer hunt: samples log store IP + symbol); the
    // drain below prints them. One-shot tool, env-gated, zero cost when off.
    {
        static int wp_state = -1;   // -1 unparsed, 0 off, 1 armed
        if (wp_state < 0) {
            const char* e = getenv("V2_WP_DS");
            wp_state = 0;
            if (e && *e && v2_vm_real_ds_ptr) {
                unsigned off = (unsigned)strtoul(e, nullptr, 16) & 0xFFFF;
                static char lbl[32];
                snprintf(lbl, sizeof(lbl), "real_ds[0x%04X]", off);
                v2_hw_wp_arm(v2_vm_real_ds_ptr + off, lbl);
                wp_state = 1;
            }
            // stage-4 writer hunt: V2_WP_SHADOW=<hex-offset> — same channel,
            // SHADOW DS byte (the evac image). Reuses the single HW slot.
            const char* e2 = getenv("V2_WP_SHADOW");
            if (!wp_state && e2 && *e2) {
                unsigned off = (unsigned)strtoul(e2, nullptr, 16) & 0xFFFF;
                v2_hw_wp_arm_ds((uint16_t)off);
                wp_state = 1;
            }
        }
        if (wp_state == 1) v2_hw_wp_drain();
    }
    // Increment frame counter at FRAME_BEGIN barrier — single sync point both
    // orig and v2 cross together. Counter stays constant for entire outer
    // frame (incl. sub_115d2 internal sub-frames where orig doesn't signal
    // intermediate phases). Both sides read same value at SFX fire moment →
    // deterministic handle hash with frame entropy works correctly.
    v2_dbg_pre_vm_iter++;
    // Phase map for scenario authoring (#47): V2_PHASE_LOG=1 prints the
    // frame counter + the phase-defining DS words every 50 frames, so a
    // synthetic .inp can target exact game phases instead of guessing.
    {
        static int phase_log = -1;
        if (phase_log < 0) { const char* e = getenv("V2_PHASE_LOG"); phase_log = (e && e[0] == '1') ? 1 : 0; }
        if (phase_log && (v2_dbg_pre_vm_iter % 50) == 0) {
            uint8_t* s_ = v2_vm_shadow_ds;
            fprintf(stderr,
                "V2-PHASE: frame=%d 25CF=%02X 25BA=%02X 3CC=%04X 25C9=%04X 3B8=%04X 447=%04X\n",
                v2_dbg_pre_vm_iter, s_[0x25CF], s_[0x25BA],
                v2gs(s_).game_mode_ac(), v2gs(s_).level_load(),
                v2gs(s_).input_edges(), v2gs(s_).quit_mode());
        }
    }
    // V2_PW_TRACE=1: password-screen input forensics (level2 replay saga) —
    // log every change of the 4 password char words (ds:0x310..0x316) and the
    // N/P/Q selector word_28923 (ds:0x443) with the frame it landed on.
    {
        static int pw_trace = -1;
        if (pw_trace < 0) { const char* e = getenv("V2_PW_TRACE"); pw_trace = (e && e[0]=='1') ? 1 : 0; }
        if (pw_trace) {
            static uint16_t prev[5] = {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF};
            uint8_t* s_ = v2_vm_shadow_ds;
            uint16_t cur[5] = {
                v2gs(s_).pw_chars(0), v2gs(s_).pw_chars(1),
                v2gs(s_).pw_chars(2), v2gs(s_).pw_chars(3),
                v2gs(s_).quit_active(),
            };
            for (int i = 0; i < 5; i++) if (cur[i] != prev[i]) {
                fprintf(stderr, "V2-PW: f%d %s[%d] %04X->%04X ('%c')\n",
                    v2_dbg_pre_vm_iter, i < 4 ? "char" : "sel", i < 4 ? i : 0,
                    prev[i], cur[i],
                    (cur[i] & 0x7F) >= 0x20 ? (char)(cur[i] & 0x7F) : '?');
                prev[i] = cur[i];
            }
        }
    }
    // V2_LADDER_SNAP=<frame>[,<frame>...]: dump the v2 render buffer + DAC
    // as a PPM at each listed frame (and frame+1) — visual check which
    // pixels use 0x75-0x78; UX stage 1 uses the list form for the scene
    // choreography strips (one run per scene instead of one per frame).
    {
        static int snapf[32];
        static int nsnap = -1;
        if (nsnap < 0) {
            nsnap = 0;
            if (const char* e = getenv("V2_LADDER_SNAP")) {
                for (const char* p = e; *p && nsnap < 32; ) {
                    int v = atoi(p);
                    if (v > 0) snapf[nsnap++] = v;
                    while (*p && *p != ',') p++;
                    if (*p == ',') p++;
                }
            }
        }
        bool snap_now = false;
        for (int i = 0; i < nsnap; i++)
            if (v2_dbg_pre_vm_iter == snapf[i] || v2_dbg_pre_vm_iter == snapf[i] + 1) snap_now = true;
        if (snap_now) {
            char fn[64]; snprintf(fn, sizeof(fn), "/tmp/ladder_f%d.ppm", v2_dbg_pre_vm_iter);
            if (v2_dbg_dump_frame_ppm(fn)) {
                // raw index map alongside (visual index forensics)
                char fn2[64]; snprintf(fn2, sizeof(fn2), "/tmp/ladder_f%d.idx", v2_dbg_pre_vm_iter);
                FILE* f2 = fopen(fn2, "wb");
                if (f2) { fwrite(v2_render_buf, 1, 320 * v2_view_rows(), f2); fclose(f2); }   // UX stage 9: 176/200/224 rows
                // index histogram of the 0x75-0x78 range for the same frame
                int cnt[4] = {0,0,0,0};
                for (int i = 0; i < 320 * v2_view_rows(); i++) {
                    uint8_t c = v2_render_buf[i];
                    if (c >= 0x75 && c <= 0x78) cnt[c - 0x75]++;
                }
                fprintf(stderr, "LADDER-SNAP[f%d] %s px75=%d px76=%d px77=%d px78=%d\n",
                    v2_dbg_pre_vm_iter, fn, cnt[0], cnt[1], cnt[2], cnt[3]);
            }
        }
    }
    // V2_LADDER_TRACE: watch the slot bit-LUT at ds:0x93BC (8 bytes) — the
    // per-slot gate byte ANDed with the enable mask; level data loads it and
    // the switch script is suspected to rewrite slot 0's byte.
    {
        static int _lw = -1;
        if (_lw < 0) _lw = getenv("V2_LADDER_TRACE") ? 1 : 0;
        if (_lw) {
            static uint8_t prev[8]; static int primed = 0;
            uint8_t* lut = v2_vm_shadow_ds + 0x93BC;
            if (!primed || memcmp(prev, lut, 8) != 0) {
                fprintf(stderr, "LADDER[f%d] LUT93BC = %02X %02X %02X %02X %02X %02X %02X %02X%s\n",
                    v2_dbg_pre_vm_iter, lut[0],lut[1],lut[2],lut[3],lut[4],lut[5],lut[6],lut[7],
                    primed ? "" : " (first)");
                memcpy(prev, lut, 8); primed = 1;
            }
        }
    }
    // V2_LADDER_TRACE: per-frame count of on-screen pixels using indices
    // 0x75-0x78 — locates the object the slot-0 window actually paints.
    {
        static int _pc = -1;
        if (_pc < 0) _pc = getenv("V2_LADDER_TRACE") ? 1 : 0;
        if (_pc) {
            int n = 0;
            for (int i = 0; i < 320 * 200; i++)
                if (v2_render_buf[i] >= 0x75 && v2_render_buf[i] <= 0x78) n++;
            static int prev_n = -1;
            if ((n > 50) != (prev_n > 50) || (n > 50 && (v2_dbg_pre_vm_iter % 200) == 0))
                fprintf(stderr, "LADDER[f%d] px7578=%d\n", v2_dbg_pre_vm_iter, n);
            prev_n = n;
        }
    }
    // V2_LADDER_TRACE: watch the DAC range 0x75..0x78 (the backward-rotating
    // slot-0 window suspected to be the level2 ladder) — log on change.
    {
        static int _ldt = -1;
        if (_ldt < 0) _ldt = getenv("V2_LADDER_TRACE") ? 1 : 0;
        if (_ldt) {
            static uint8_t prev[12];
            static int primed = 0;
            if (memcmp(prev, v2_dac_shadow + 0x75 * 3, 12) != 0) {
                const uint8_t* d = v2_dac_shadow + 0x75 * 3;
                fprintf(stderr, "LADDER[f%d] DAC75-78 = %02X%02X%02X %02X%02X%02X %02X%02X%02X %02X%02X%02X%s\n",
                    v2_dbg_pre_vm_iter, d[0],d[1],d[2],d[3],d[4],d[5],d[6],d[7],d[8],d[9],d[10],d[11],
                    primed ? "" : " (first)");
                memcpy(prev, d, 12); primed = 1;
            }
        }
    }
    v2_audit_reset_fire_counters();
    // Phase D step 1: GameState serializer roundtrip on the live shadow DS
    // (V2_GS_ROUNDTRIP=1). Every frame: DS -> typed struct -> DS' must be
    // byte-identical — proves field encodings + coverage on real data.
    {
        static int gs_rt = -1;
        if (gs_rt < 0) { const char* e = getenv("V2_GS_ROUNDTRIP"); gs_rt = (e && e[0]=='1') ? 1 : 0; }
        if (gs_rt) {
            // one-shot live-DS dump for carve research (V2_GS_DUMP_DS=<path>)
            static int dumped = 0;
            const char* df = getenv("V2_GS_DUMP_DS");
            int dumpf = 300;
            if (const char* fe = getenv("V2_GS_DUMP_FRAME")) dumpf = atoi(fe);
            if (df && !dumped && v2_dbg_pre_vm_iter >= dumpf) {
                FILE* f = fopen(df, "wb");
                if (f) { fwrite(v2_vm_shadow_ds, 1, 0x10000, f); fclose(f); dumped = 1; }
            }
            // named-field text snapshot (V2_GS_DUMP_TEXT=<path>), same pacing
            static int tdumped = 0;
            const char* tf = getenv("V2_GS_DUMP_TEXT");
            if (tf && !tdumped && v2_dbg_pre_vm_iter >= dumpf) {
                v2_gs_dump_text(v2_vm_shadow_ds, tf);
                tdumped = 1;
            }
            char tag[32]; snprintf(tag, sizeof(tag), "f%d", v2_dbg_pre_vm_iter);
            int gs_diffs = v2_gs_roundtrip_check(v2_vm_shadow_ds, tag);
#ifdef HEADLESS
            // canon: a serializer identity break is a divergence, not a log line
            if (gs_diffs > 0) {
                char buf[64]; snprintf(buf, sizeof(buf), "%d roundtrip byte diffs", gs_diffs);
                headless_dump_divergence("gs-roundtrip", v2_dbg_pre_vm_iter, buf);
            }
#else
            (void)gs_diffs;
#endif
        }
    }
    // #61 native AIL: pump the verify-pair sequencer (V2_ONLY: the audible
    // one). Default is frame-based again (#83) — the audible sink ticks on
    // the audio thread instead.
    v2_nopl_pump();
    // (#85) AIL call-parity + OPL-stream parity barrier check (both worlds
    // quiescent here; resets the per-frame counters).
    v2_ail_parity_verify(v2_dbg_pre_vm_iter);
    // (#85 batch 3) semantic GameState invariants on the shadow image —
    // catches corruption classes byte-diff only shows post-factum. Iron
    // ones only (each proven by construction):
    //   (a) the three VGA page roles are a permutation of {0,0x34,0x68};
    //   (b) the command-buffer cursors keep read <= write (108a5 resets
    //       both to 0; write grows, read chases).
    {
        uint8_t* s_ = v2_vm_shadow_ds;
        uint16_t p1 = v2gs(s_).page_draw();
        uint16_t p2 = v2gs(s_).page_shown();
        uint16_t p3 = v2gs(s_).page_bg();
        uint16_t lo = p1 < p2 ? (p1 < p3 ? p1 : p3) : (p2 < p3 ? p2 : p3);
        uint16_t hi = p1 > p2 ? (p1 > p3 ? p1 : p3) : (p2 > p3 ? p2 : p3);
        uint16_t mid = (uint16_t)(p1 ^ p2 ^ p3 ^ lo ^ hi);
        bool pages_ok = (lo == 0 && mid == 0x34 && hi == 0x68);
        uint16_t crd = v2gs(s_).cmd_read();
        uint16_t cwr = v2gs(s_).cmd_write();
        bool cmd_ok = (crd <= cwr);
        if (!pages_ok || !cmd_ok) {
            fprintf(stderr, "V2-GSINV-DIVERGE[f%d]: pages=%04X/%04X/%04X%s cmd=%04X..%04X%s\n",
                    v2_dbg_pre_vm_iter, p1, p2, p3, pages_ok ? "" : " BAD",
                    crd, cwr, cmd_ok ? "" : " BAD");
#ifdef HEADLESS
            headless_dump_divergence("gs-invariant", v2_dbg_pre_vm_iter,
                                     pages_ok ? "cmd cursor order" : "page role permutation");
#endif
        }
    }
    // v2_input_snapshot set by seg000 right after orig sub_12352 reads input_keys
    // SDL spec-key snapshot — covers V2_ONLY where seg000 sub_12352 doesn't run.
    // In test mode seg000 also takes snapshot at sub_12352 line 5623; both
    // paths update the same buffer so worst case it's refreshed twice/frame.
    sdl_spec_snapshot_take();
    // SFX stale-slot cleanup (fix #126 elevator sound regression).
    //
    // Orig DOS used AIL ISR callback to clear DS slot on natural-end immediately.
    // Our SDL port doesn't have that, so DS slot stays stale after audio ends
    // naturally. Then orig sub_177bb scan for free slot (cur==0xFFFF) finds NONE
    // — new SFX plays but handle isn't stored. Subsequent sub_1782a/1787f stop
    // by seq can't find matching slot → no-op → elevator/platform sound never
    // explicitly stops (only natural-ends after 1-2s, then immediately re-fired
    // by next animation tick = perceived as continuous loop).
    //
    // Earlier fix put is_handle_active() check inside sub_177bb scan loop, but
    // that raced between orig main thread and v2 mirror thread (both call
    // sub_177bb in parallel, see different pool states → different slot choices
    // → DS-DIFF at 0x9910). Reverted.
    //
    // Fix done HERE at FRAME_BEGIN sync point: orig main thread is blocked on
    // v2_signal_phase, no race possible. Both real_ds and shadow_ds updated
    // with same is_handle_active result → byte-identical mirror preserved.
    // #79: the SDL-pool stale-slot machinery is gone — the native driver owns
    // slot reuse (fnAE status + fn98 release, the DOS mechanism). Only the
    // DS-vs-DS symmetry check remains in test mode.
#ifndef V2_ONLY
    {
        v2_verify_audio_slots_symmetry(v2_vm_real_ds_ptr, v2_vm_shadow_ds, v2_dbg_pre_vm_iter);
    }
#endif
#ifdef V2_RENDER_FROM_SHADOW
    v2_vm_in_frame = true;
#endif
    v2_vm_init_table();
    uint8_t* ds = v2_m2c_base + ((uint32_t)ds_val << 4);
    v2_vm_reset_frame_state(ds);
    v2_current_ds_val = ds_val;

    // Level change detection — only for initial load.
    // Subsequent level transitions are driven by v2_phase_frame_end's end-of-frame check
    // (sets bit 0 of shadow[0x0334]) → PRE_VM sub_10138 → v2_load_level_11080.
    // This matches the original game architecture.
    if (v2_current_level == 0xFFFF) {
        uint16_t target_level = v2gs(v2_vm_shadow_ds).level_load();
        printf("V2: initial level load → %d, running v2_load_level_11080\n", target_level);
        v2_load_level_11080(v2_vm_shadow_ds);
        v2_current_level = target_level;
    }
    v2_frame_active = true;
    // Keyboard scancode dispatch (F10/X/F4/Q/etc) — implemented via render thread
    // sdl_spec_state[256] + sdl_spec_get(off). sub_10350/sub_108c8/etc read snap
    // values at orig+v2 mirror sites. INT 9 ISR replication semantically complete.
}

void v2_phase_pre_vm(uint16_t ds_val) {
    if (!v2_frame_active) return;
    // NOTE: counter increment moved to v2_phase_frame_begin (FRAME_BEGIN barrier)
    // so that orig+v2 see same v2_dbg_pre_vm_iter throughout the entire outer
    // frame — including sub_115d2 internal sub-frames where orig doesn't signal.
    // PSNAP compare: at v2_phase_pre_vm entry, v2 shadow should match orig's
    // FRAME_BEGIN snapshot (= state right before any pre-VM work).
    v2_compare_phase_snap(V2_PSNAP_FRAME_BEGIN, "v2_phase_pre_vm");
    // Arm HW WP on real_ds[0x8FB8] (row_offset[40] entry) at frame 1.
    // We want to catch the writer that produces orig's value 0x2E20 vs shadow's 0x2D00.
    // DISABLED: v2_watch_302 arms on real_ds[0x302] for music mute investigation.
    // { static int _f = 0; _f++;
    //   if (_f == 1 && v2_vm_real_ds_ptr) {
    //       fprintf(stderr, "HW-WP-PREARM[f%d]: arming real_ds[0x8FB8] (row_offset[40])\n", _f);
    //       v2_hw_wp_arm(v2_vm_real_ds_ptr + 0x8FB8, "real_ds[0x8FB8]");
    //   }
    // }
    // Snapshot ds:0x32F BEFORE pre-VM modifies it (sub_10138 INC)
    v2_pre_vm_32F_snapshot = v2gs(v2_vm_shadow_ds).transition();
    v2_game_loop_pre_vm(v2_vm_shadow_ds, ds_val);
    // sub_11b0b: portrait/sound state sync. orig calls this per-frame from sub_115d2
    // (eip 0x163B). v2 missed this — caused ds:0x423 to stay at init value 6 while
    // orig updated it to ds:0x15AD.
    v2_portrait_sync_11b0b_per_frame(v2_vm_shadow_ds);
    v2_hw_wp_drain(); // read HW watchpoint samples

    // Post-pre_vm DS compare: both orig and v2 have done their pre-VM functions.
    // Real DS = after orig sub_12352..sub_1673c. Shadow DS = after v2 pre_vm.
    static int pre_vm_frame = 0;
    pre_vm_frame++;
    if (v2_vm_real_ds_ptr) {
        v2_judge_add(V2_JS_PRE_VM_DS);
        uint8_t* real = v2_vm_real_ds_ptr;
        uint8_t* shad = v2_vm_shadow_ds;
        int ds_diffs = 0;
        for (uint32_t i = 0; i < 0x10000; i += 2) {
            uint16_t rv = *(uint16_t*)(real + i);
            uint16_t sv = *(uint16_t*)(shad + i);
            if (rv != sv) {
                if (v2_ds_hash_skip(i)) continue;
                if (ds_diffs == 0) {
                    fprintf(stderr, "V2-PRE-VM-CMP[f%d]: level=0x%04X DIFFS:\n", pre_vm_frame,
                            v2gs(real).level());
                }
                if (ds_diffs < 20)
                    fprintf(stderr, "  0x%04X: real=%04X shadow=%04X\n", (uint16_t)i, rv, sv);
                ds_diffs++;
            }
        }
        // Only print summary if there are actual diffs (avoid 600+ "diffs=0" lines/run)
        if (ds_diffs > 0) {
            fprintf(stderr, "V2-PRE-VM-CMP[f%d]: total diffs=%d\n", pre_vm_frame, ds_diffs);
            fflush(stderr);
        }
        // ITEM-TRAP: log ds:0x3E4..0x402 (HUD item slots) + 0x3FC mirror when changed
        // — comparing real (orig) vs shadow (v2) slot-by-slot.
        {
            int item_diffs = 0;
            for (int i = 0; i < 0x18; i += 2) {
                uint16_t r3e4 = v2gs(real).hud_items(i / 2);
                uint16_t s3e4 = v2gs(shad).hud_items(i / 2);
                uint16_t r3fc = v2gs(real).hud_items_prev(i / 2);
                uint16_t s3fc = v2gs(shad).hud_items_prev(i / 2);
                if (r3e4 != s3e4 || r3fc != s3fc) {
                    if (item_diffs == 0)
                        fprintf(stderr, "ITEM-TRAP[f%d]: HUD slot diffs:\n", pre_vm_frame);
                    fprintf(stderr, "  slot=%d ds:0x3E4+%d real=%04X v2=%04X | ds:0x3FC+%d real=%04X v2=%04X\n",
                        i/2, i, r3e4, s3e4, i, r3fc, s3fc);
                    item_diffs++;
                }
            }
        }

        // Also compare animation segment (ES data)
        uint16_t anim_seg = v2gs(real).seg_anim();
        if (anim_seg != 0 && v2_m2c_base) {
            uint8_t* real_anim = v2_m2c_base + ((uint32_t)anim_seg << 4);
            int anim_diffs = 0;
            for (uint32_t j = 0; j < 0xC000 && anim_diffs < 5; j += 2) { // only bytecode range, 0xC000+ is VGA rendering data
                uint16_t ra = *(uint16_t*)(real_anim + j);
                uint16_t sa = *(uint16_t*)(v2_vm_shadow_animdata + j);
                if (ra != sa) {
                    if (anim_diffs == 0)
                        fprintf(stderr, "V2-ANIM-CMP[f%d]: seg=%04X DIFFS:\n", pre_vm_frame, anim_seg);
                    fprintf(stderr, "  anim[0x%04X]: real=%04X shadow=%04X\n", (uint16_t)j, ra, sa);
                    anim_diffs++;
                }
            }
            if (anim_diffs > 0)
                fprintf(stderr, "V2-ANIM-CMP: total anim diffs=%d+\n", anim_diffs);
        }
    }
}
void v2_phase_vm(uint16_t ds_val) {
    if (!v2_frame_active) return;
    // PSNAP compare: v2 shadow at VM phase entry should match orig PRE_VM_END snap
    // (= both have just finished pre-VM work). Catches divergence in pre-VM.
    v2_compare_phase_snap(V2_PSNAP_PRE_VM_END, "v2_phase_vm");
    memset(v2_vm_step_per_obj, 0, sizeof(v2_vm_step_per_obj));
    static int _vm_frame = 0; _vm_frame++;
    // Animdata compare at es:94D7 to find when it diverges
    if (v2_m2c_base && v2_vm_real_ds_ptr) {
        uint16_t anim_seg = *(uint16_t*)(v2_vm_real_ds_ptr + DS_SEG_ANIM);
        if (anim_seg) {
            uint8_t* orig_anim = v2_m2c_base + (uint32_t)anim_seg * 16;
            uint8_t orig_byte = orig_anim[0x94D7];
            uint8_t v2_byte = v2_vm_shadow_animdata[0x94D7];
            static bool _anim_diverged = false;
            if (orig_byte != v2_byte && !_anim_diverged) {
                _anim_diverged = true;
                fprintf(stderr, "V2-ANIM-DIVERGE[f%d]: es:94D7 orig=%02X v2=%02X\n",
                    _vm_frame, orig_byte, v2_byte);
                // Dump surrounding bytes
                fprintf(stderr, "  orig[94D0..94DF]:");
                for (int i = 0; i < 16; i++) fprintf(stderr, " %02X", orig_anim[0x94D0+i]);
                fprintf(stderr, "\n  v2  [94D0..94DF]:");
                for (int i = 0; i < 16; i++) fprintf(stderr, " %02X", v2_vm_shadow_animdata[0x94D0+i]);
                fprintf(stderr, "\n");
            }
        }
    }
    v2_trace_len = 0;
    v2_coll_trace_len = 0;  // #175

    // sub_14207 init: sub_15517 + clear priority + collision (eip 0x4207-0x4210)
    v2_vm_pass_14207_init(v2_vm_shadow_ds);

    // Re-read ds:0x372 each iteration — VM opcode 0x14 creates objects and increases table_end
    for (uint16_t si = 0; si < v2gs(v2_vm_shadow_ds).obj_count(); si += 2) {
        v2_vm_execute_object(v2_vm_shadow_ds, si);
        // Priority object loop: exact replica of sub_14207 loc_14219..loc_14241
        uint16_t prio_count = v2gs(v2_vm_shadow_ds).prio_count();
        if (prio_count != 0) {
            for (uint16_t di = 0; (int16_t)di < (int16_t)prio_count; di++) {
                uint16_t prio_obj = *(uint16_t*)(v2_vm_shadow_ds + di + DS_PRIO_QUEUE) & 0xFF;
                v2_vm_execute_object(v2_vm_shadow_ds, prio_obj);
            }
            v2gs(v2_vm_shadow_ds).prio_count(0);
        }
    }
    // Anim cmd count verify
    { static int _acf = 0; _acf++;
      if (v2_vm_real_ds_ptr) {   // test mode: the game build has no original, its count stays 0
          v2_judge_add(V2_JS_ANIM_COUNT);
          if (v2_orig_anim_cmd_count != v2_v2_anim_cmd_count) {
              fprintf(stderr, "V2-ANIM-COUNT[f%d]: MISMATCH orig=%d v2=%d\n",
                  _acf, v2_orig_anim_cmd_count, v2_v2_anim_cmd_count);
          }
      }
      v2_orig_anim_cmd_count = 0;
      v2_v2_anim_cmd_count = 0;
    }
    // Full DS compare right after both VMs complete, before post-VM
    { static int _pvf = 0; _pvf++;
      if (v2_vm_real_ds_ptr) {
          v2_judge_add(V2_JS_AFTER_VM_DS);
          uint8_t* r = v2_vm_real_ds_ptr;
          uint8_t* s = v2_vm_shadow_ds;
          int dc = 0;
          for (uint32_t i = 0; i < 0x10000 && dc < 10; i += 2) {
              if (v2_ds_hash_skip(i)) continue;
              uint16_t rv = *(uint16_t*)(r + i), sv = *(uint16_t*)(s + i);
              if (rv != sv) {
                  fprintf(stderr, "V2-AFTER-VM[f%d]: DIFF 0x%04X r=%04X s=%04X\n", _pvf, (uint16_t)i, rv, sv);
                  dc++;
              }
          }
          if (dc > 0) fprintf(stderr, "V2-AFTER-VM[f%d]: level=0x%04X %d diffs\n",
              _pvf, v2gs(s).level(), dc);
      }
    }
}

// Render-thread tick counter — incremented by render thread after each
// (orig+v2) render_callback pair completes. v2_phase_post_vm waits for at
// least one tick so shadow[0x7EFE] palette flag is cleared before
// trace_compare. Mirrors how orig main thread's signal_phase blocking gives
// render thread time to clear real[0x7EFE] before next phase.
std::atomic<uint64_t> v2_render_tick{0};
std::condition_variable v2_render_tick_cv;
std::mutex v2_render_tick_mutex;
void v2_phase_post_vm(uint16_t ds_val) {
    if (!v2_frame_active) return;
    // SFX audit L1: per-frame count check (orig vs v2 SFX call counts).
    // Called at frame boundary (post-VM) — by now both threads have processed VM ops.
    v2_audit_check_frame_end();
    v2_audit_periodic();  // L2 match every 60 frames
    v2_dbg_post_vm_iter++;
    v2_in_phase_post_vm = true;
    // PSNAP compare: v2 shadow should match orig VM_END (both just finished main VM).
    v2_compare_phase_snap(V2_PSNAP_VM_END, "v2_phase_post_vm");
    // #88 forensics (V2_CMDQ_LOG=1): post-VM cmd-queue pointers of BOTH worlds.
    {
        static int _cq = -1;
        if (_cq < 0) _cq = getenv("V2_CMDQ_LOG") ? 1 : 0;
        if (_cq && v2_m2c_base && v2_current_ds_val) {
            uint8_t* rds = v2_m2c_base + ((uint32_t)v2_current_ds_val << 4);
            fprintf(stderr, "CMDQ-POSTVM[f%d]: orig wr=%04X rd=%04X | v2 wr=%04X rd=%04X\n",
                    v2_dbg_pre_vm_iter,
                    v2gs(rds).cmd_write(), v2gs(rds).cmd_read(),
                    v2gs(v2_vm_shadow_ds).cmd_write(), v2gs(v2_vm_shadow_ds).cmd_read());
        }
    }
#ifndef V2_ONLY
    // Wait for one render-thread tick — render thread runs orig render_callback
    // (clears real[0x7EFE]) + v2_render_callback (clears shadow[0x7EFE]) back-to-back.
    // Without this wait, v2 game thread (which doesn't block in signal_phase like
    // orig main does) may run trace_compare before render thread cycles, catching
    // shadow[0x7EFE]=4 while real was already cleared during orig's prior signal
    // blocking. Wait ensures both real and shadow are in same post-cycle state.
    // V2_ONLY: render.cpp doesn't run → tick never increments → wait always times
    // out at full 50ms → 50ms wasted per frame. No verify in V2_ONLY anyway.
    {
        uint64_t start_tick = v2_render_tick.load(std::memory_order_acquire);
        std::unique_lock<std::mutex> lk(v2_render_tick_mutex);
        v2_render_tick_cv.wait_for(lk, std::chrono::milliseconds(50), [&]{
            return v2_render_tick.load(std::memory_order_acquire) > start_tick;
        });
    }
#endif
    v2_game_loop_post_vm(v2_vm_shadow_ds);
#ifndef V2_ONLY
    // #175: collision-VM trace compare — placed AFTER v2_game_loop_post_vm,
    // because v2's collision VM (v2_run_collision_vm) runs inside it. orig's
    // collision ran earlier (before the post-VM barrier), so both traces are
    // populated here. First mismatch pinpoints the diverging collision op.
    v2_vm_coll_trace_compare();
#endif
    v2_vm_verify_subsprites(ds_val);
    v2_vm_verify_fs(ds_val);
#ifndef V2_ONLY
    // Trace comparison: both orig and v2 VM have finished, compare opcode traces.
    // Disabled in V2_ONLY: orig doesn't run, orig_trace stays empty, would always mismatch.
    v2_vm_trace_compare();
#endif
    v2_in_phase_post_vm = false;
}

void v2_phase_render1(uint16_t ds_val) {
    if (!v2_frame_active) return;
    // PSNAP compare: v2 shadow should match orig POST_VM_END.
    v2_compare_phase_snap(V2_PSNAP_POST_VM_END, "v2_phase_render1");
    uint8_t* s = v2_vm_shadow_ds;
    // Debug: trace sub-sprite Y inputs for transition frame
    // sub_111a1 clears 0x44D..0x204D. Sub-sprite Y at 0x77F is in this range.
    // After sub_11080, 0x77F should be 0. Any non-zero value is a residual from sub_115d2.
    // Both orig and v2 leave residuals — they just differ by 2.
    // Fix: clear sub-sprite residuals after sub_11080 transition, before first render.
    // This matches what happens in the original when the game loop restarts.

    // sub_12fc6(bx=0): sub-sprite position update type 0 (eip 0x004B) —
    // consolidated into v2_subsprite_walk_12fc6 (exact sub_1227e + object/slot do-while).
    v2_subsprite_walk_12fc6(s);

    // sub_10130: VGA vsync wait (eip 0x004E)
    v2_vsync_wait_10130(s);

    // sub_1DE05 (render 1, eip 0x0051)
    v2_bg_latch_1DE05(s);
    // v2 single-buffer rendering: redraw tile background + sprites here. The full
    // v2_do_render() helper used to be called but it ALSO invokes v2_glyph_flush_1E0C7,
    // which gets called again 6 lines below — caused 0x98DC throttle to advance
    // 1 ahead of orig per game tick (orig calls sub_1e0c7 ONCE per pass at eip 0x006C).
    v2_draw_tiles(v2_current_ds_val);
    v2_pixwatch_stage("p2a-tiles");
    // Early sprite layer — orig sub_1de05 point: moving objects are erased and
    // repainted here, BEFORE the sub_165aa/16661 anim-state updates. (Static
    // objects' page pixels also correspond to this state.)
    v2_draw_sprites(v2_current_ds_val);
    v2_pixwatch_stage("p2a-sprites");
    // sub_165aa + sub_16661 + sub_1406d
    v2_game_loop_post_render(v2_vm_shadow_ds);
    // Late sprite layer — orig sub_1dd9c point (AFTER the anim updates):
    // v2_late_sprites_1DD9C is the full orig loop (gate → VGA pixels via the
    // shadow-VGA type engines → DEC → sub_1cd7d OR3 per object, orig call order).
    v2_late_sprites_1DD9C(v2_vm_shadow_ds);
    v2_draw_sprites_late(v2_current_ds_val);
    v2_pixwatch_stage("p2a-sprites-late");

    // FS verification: FS-SNAP-173c7 (snapshot-based) — a live-FS compare here
    // raced with orig timing and was removed.
    // sub_1C8F1: flagged tiles
    v2_dirty_tile_scan_1C8F1(v2_vm_shadow_ds, 0xFFFE); v2_draw_flagged_tiles(v2_current_ds_val);
    // sub_1E0C7: UI
    v2_glyph_flush_1E0C7(v2_vm_shadow_ds);
    v2_draw_ui(v2_current_ds_val);
    // sub_16775: page flip 1
    v2_page_flip_16775(v2_vm_shadow_ds);
}

void v2_phase_post_flip1(uint16_t ds_val) {
    if (!v2_frame_active) return;
    // PSNAP compare: catches divergence in render1 (sub_1DE05/sub_1DD9C/sub_1c8f1/sub_1e0c7/sub_16775).
    v2_compare_phase_snap(V2_PSNAP_RENDER1_END, "v2_phase_post_flip1");
    uint8_t* s = v2_vm_shadow_ds;
    // sub_12E16 (seg000 6049-6057): active-viking death check — advance
    // [3C2] to the next living viking; none left → FRAME_FLAGS bit1.
    {
        uint16_t si = v2_viking_pick_next_12e2d(s, v2gs(s).active_viking());
        v2gs(s).active_viking(si);                     // 6051
        if (si == 0xFFFF) v2gs(s).frame_flags(v2gs(s).frame_flags() | (2));     // 6052-6054
    }
    // sub_15530: collision pass 2
    v2_coll_sweep_15530(s);
    // sub_10704: scroll clamp 1
    {
        auto scroll_lr = [&](int dir, uint16_t amount) {
            if (v2gs(s).scroll_lock_x() != 0) return;
            int16_t ax;
            if (dir < 0) {
                ax = (int16_t)v2gs(s).viewport_x() - (int16_t)amount;
                if (ax < 0) ax = 0;
            } else {
                ax = v2gs(s).viewport_x() + amount;
                uint16_t limit = v2gs(s).scroll_limit_x();
                if ((uint16_t)ax >= limit) ax = limit;
            }
            uint16_t dx = (dir < 0) ? (v2gs(s).viewport_x() - (uint16_t)ax) : ((uint16_t)ax - v2gs(s).viewport_x());
            v2gs(s).viewport_x((uint16_t)ax);
            v2gs(s).scroll_col((uint16_t)ax >> 3);
            v2gs(s).scroll_delta_x(dx);
        };
        auto scroll_ud = [&](int dir, uint16_t amount) {
            if (v2gs(s).scroll_lock_y() != 0) return;
            int16_t ax;
            if (dir < 0) {
                ax = (int16_t)v2gs(s).viewport_y() - (int16_t)amount;
                if (ax < 0) ax = 0;
            } else {
                ax = v2gs(s).viewport_y() + amount;
                uint16_t limit = v2gs(s).scroll_limit_y();
                if ((uint16_t)ax >= limit) ax = limit;
            }
            uint16_t dx = (dir < 0) ? (v2gs(s).viewport_y() - (uint16_t)ax) : ((uint16_t)ax - v2gs(s).viewport_y());
            v2gs(s).viewport_y((uint16_t)ax);
            v2gs(s).scroll_row((uint16_t)ax >> 3);
            v2gs(s).scroll_delta_y(dx);
        };
        uint16_t v;
        v = v2gs(s).scroll_amt_left();
        if (v != 0) scroll_lr(-1, *(uint16_t*)(s + v * 2 + DS_SCROLL_STEP1_TBL));
        else { v = v2gs(s).scroll_amt_right(); if (v != 0) scroll_lr(1, *(uint16_t*)(s + v * 2 + DS_SCROLL_STEP1_TBL)); }
        v = v2gs(s).scroll_amt_up();
        if (v != 0) scroll_ud(-1, *(uint16_t*)(s + v * 2 + DS_SCROLL_STEP1_TBL));
        else { v = v2gs(s).scroll_amt_down(); if (v != 0) scroll_ud(1, *(uint16_t*)(s + v * 2 + DS_SCROLL_STEP1_TBL)); }
    }
    // sub_12fcb: sub-sprite position update, delta type 1 — consolidated.
    v2_subsprite_walk_12fcb(s);
    // sub_12d2c: invincibility timer
    v2_flash_timers_12d2c(s);   // extracted (unit 69) — was an inline copy

    // sub_10130: VGA vsync wait (eip 0x0083) — last in POST_FLIP1 block
    v2_vsync_wait_10130(s);

    // Post-flip1 DS compare: detect render-phase diffs
    if (v2_vm_real_ds_ptr) {
        static int _pf1f = 0; _pf1f++;
        v2_judge_add(V2_JS_POST_FLIP1);
        {
            uint32_t h_orig = v2_ds_hash(v2_vm_real_ds_ptr);
            uint32_t h_v2 = v2_ds_hash(s);
            if (h_orig != h_v2) {
                fprintf(stderr, "V2-POST-FLIP1[f%d]: DS HASH MISMATCH orig=%08X v2=%08X\n", _pf1f, h_orig, h_v2);
                // Find first differing addresses (NO skip filter — show ALL diffs)
                int dc = 0;
                for (uint32_t i = 0; i < 0x10000 && dc < 10; i += 2) {
                    uint16_t rv = *(uint16_t*)(v2_vm_real_ds_ptr + i);
                    uint16_t sv = *(uint16_t*)(s + i);
                    if (rv != sv) {
                        fprintf(stderr, "  0x%04X: orig=%04X v2=%04X%s\n", (uint16_t)i, rv, sv,
                            v2_ds_hash_skip(i) ? " [SEG]" : "");
                        dc++;
                    }
                }
            }
        }
    }
}

void v2_phase_render2(uint16_t ds_val) {
    if (!v2_frame_active) return;
    // PSNAP compare: catches divergence in post_flip1 (12e16/15530/10704/12fcb/12d2c).
    v2_compare_phase_snap(V2_PSNAP_POST_FLIP1_END, "v2_phase_render2");
    // Mirrors orig pass 2 (eip 0x0086..0x00A6).
    // sub_1DE05 (render 2)
    v2_bg_latch_1DE05(v2_vm_shadow_ds);
    // 3-PASS SUB-FRAME 2: orig renders to a DIFFERENT VGA page here, with sub-sprite
    // positions updated by post_flip1's sub_12fcb (delta_type1 = 1/3 of remaining delta).
    // For 60fps animation parity v2 must redraw tiles+sprites at this intermediate
    // position too. Without this, render2/render3 show same buffer as render1
    // (effective 20fps animation).
    v2_draw_tiles(v2_current_ds_val);
    v2_pixwatch_stage("p2b-tiles");
    // Early sprite layer (orig sub_1de05 point) — see render1 note.
    v2_draw_sprites(v2_current_ds_val);
    v2_pixwatch_stage("p2b-sprites");
    // sub_165aa + sub_16661 + sub_1406d
    v2_game_loop_post_render(v2_vm_shadow_ds);
    // Late sprite layer (orig sub_1dd9c point, gate before DEC) — render1 note.
    v2_late_sprites_1DD9C(v2_vm_shadow_ds);
    v2_draw_sprites_late(v2_current_ds_val);
    v2_pixwatch_stage("p2b-sprites-late");
    // sub_1C8F1
    v2_dirty_tile_scan_1C8F1(v2_vm_shadow_ds, 0xFFFE); v2_draw_flagged_tiles(v2_current_ds_val);
    // sub_1E0C7
    v2_glyph_flush_1E0C7(v2_vm_shadow_ds);
    v2_draw_ui(v2_current_ds_val);
    // sub_16775: page flip 2
    v2_page_flip_16775(v2_vm_shadow_ds);
}

void v2_phase_post_flip2(uint16_t ds_val) {
    if (!v2_frame_active) return;
    // PSNAP compare: catches divergence in render2.
    v2_compare_phase_snap(V2_PSNAP_RENDER2_END, "v2_phase_post_flip2");
    uint8_t* s = v2_vm_shadow_ds;
    // orig block 7 (eips 0xA9-0xB8): sub_10753 → sub_13c0c → sub_12fd0 →
    // sub_11792 → sub_101be → sub_10130. v2 mirrors in same order.
    // (previously v2_vsync_wait_10130 was at START — moved to END to match orig).
    // sub_10753: scroll clamp 2 — consolidated into v2_scroll_step2_10753
    // (v2_scroll_apply, table 0x2B80; lambdas removed).
    v2_scroll_step2_10753(s);
    // sub_13c0c: viewport bounds — consolidated (this was a FOURTH copy, and
    // like the others it carried the sign-of-difference JL/JGE model; the
    // single v2_despawn_bounds_13c0c has the corrected operand-compare semantics).
    v2_despawn_bounds_13c0c(s);
    // sub_12fd0: sub-sprite update, delta type 2 — consolidated.
    v2_subsprite_walk_12fd0(s);
    // sub_11792: per-frame HUD update — extracted chain incl. its gate
    // (healthbars 120ff → item sync 12199 with the orig DI-clobber bug →
    // selector sync 1205B → portraits 11b0b). See v2_hud_update_11792.
    v2_hud_update_11792(s);
    // sub_101be: palette cycling (eip 0xB5). DECs ds:[si+0x258C] for 8 channels;
    // when timer→0, rotates palette buffer at 0x8202+ and 0x7F02+, signals
    // word_303DE=2 (handled by v2_render_callback dispatch to sub_10ffc).
    // Without this call ds:0x258C..0x2591 diverges from orig — task #65 root.
    v2_pal_ui_cycle_101be(s);
    // sub_10130: VGA vsync wait (eip 0xB8) — last in POST_FLIP2 block (matches orig).
    v2_vsync_wait_10130(s);
}

void v2_phase_render3(uint16_t ds_val) {
    if (!v2_frame_active) return;
    // PSNAP compare: catches divergence in post_flip2 (10753/13c0c/12fd0/11792/101be).
    v2_compare_phase_snap(V2_PSNAP_POST_FLIP2_END, "v2_phase_render3");
#ifndef V2_ONLY
    // Task #105: the probe compares against the orig-DAC shadow (drawPalette,
    // fed by the m2c OUT 3C8/3C9 mirror sites). In V2_ONLY those sites are
    // not compiled, the orig DAC stays zeros, and every set color reported
    // as "diverged" — structural noise, not a verify signal. Verify builds
    // keep the probe unchanged.
    v2_palette_probe(v2_vm_shadow_ds);
#endif
    // Mirrors orig pass 3 (eip 0x00BB..0x00D8).
    // sub_1DE05 (render 3)
    v2_bg_latch_1DE05(v2_vm_shadow_ds);
    // 3-PASS SUB-FRAME 3: orig renders to 3rd VGA page with sub-sprite positions
    // updated by post_flip2's sub_12fd0 (delta_type2 = 1/3 of remaining delta).
    v2_draw_tiles(v2_current_ds_val);
    v2_pixwatch_stage("r3-tiles");
    // Early sprite layer (orig sub_1de05 point) — see render1 note.
    v2_draw_sprites(v2_current_ds_val);
    v2_pixwatch_stage("r3-sprites");
    // sub_165aa + sub_16661 (NO sub_1406d — orig block 8 eips 0xC0/0xC3 only,
    // unlike blocks 4/6 which also call sub_1406d at eip 0x5C/0x91).
    v2_game_loop_post_render(v2_vm_shadow_ds, /*include_anim_queue=*/false);
    v2_pixwatch_stage("r3-post_render");
    // Late sprite layer (orig sub_1dd9c point, gate before DEC) — render1 note.
    v2_late_sprites_1DD9C(v2_vm_shadow_ds);
    v2_draw_sprites_late(v2_current_ds_val);
    v2_pixwatch_stage("r3-1DD9C");
    // sub_1C8F1 (flagged tiles)
    v2_dirty_tile_scan_1C8F1(v2_vm_shadow_ds, 0xFFFE); v2_draw_flagged_tiles(v2_current_ds_val);
    v2_pixwatch_stage("r3-flagged");
    // sub_1E0C7 (UI)
    v2_glyph_flush_1E0C7(v2_vm_shadow_ds);
    v2_draw_ui(v2_current_ds_val);
    v2_pixwatch_stage("r3-ui");
    // sub_16775 (page flip 3)
    v2_page_flip_16775(v2_vm_shadow_ds);
    // A2: per-frame render-buffer compare orig drawBuffer vs v2_render_buf.
    // Both formats are 1-byte-per-pixel linear (m2c port flattened VGA Mode X).
    // Catches render bugs (e.g., #120 dialog cut-off, #125 ladder palette anim)
    // that don't show as DS divergence — pixel-level only.
    {
        v2_verify_render_buf(v2_dbg_pre_vm_iter);
    }
}

// №59 (M2): orig eips 0xDB..0xE1 — word_30C14=0 + sub_108c8. Signaled BEFORE
// sub_1086f (its own PRE_SUB_1086F barrier + the loc_108a5 flip/vsync tail),
// so the audio-tick mirror lands in orig call order.
void v2_phase_audio_tick(uint16_t ds_val) {
    (void)ds_val;
    if (!v2_frame_active) return;
    uint8_t* s = v2_vm_shadow_ds;
    v2gs(s).counter_8734(0);   // word_30C14 = 0 (eip 0x00DB)
    // sub_108c8 (eip 0x00E1): sound crossfade — ALT+S/M toggles + SDL
    // stop/play_xmidi_external.
    v2_audio_tick_108c8(s);
}

void v2_phase_post_flip3(uint16_t ds_val) {
    if (!v2_frame_active) return;
#ifdef HEADLESS
    // HEADLESS: enforce --max-frames timeout. Exit cleanly when reached.
    headless_check_exit();
#elif defined(V2_ONLY)
    // The windowed game build stops at the same point as the headless builds — after the
    // third flip of frame N — instead of wherever the presenter thread's check happened
    // to catch the game thread (0..6 publishes of jitter in the tail of a replay).
    if (g_v2only_max_frames > 0 && v2_dbg_pre_vm_iter >= g_v2only_max_frames) v2_only_clean_exit("max-frames");
#endif
    // PSNAP compare MOVED to end of body — see comment below.
    // Previously compared RENDER3_END here, but produced false-positive PSNAP-DIVERGE
    // because v2 PRE_SUB_1086F barriers (cmd dispatch) fired BETWEEN orig RENDER3_END
    // snap and orig POST_FLIP3 signal, leaving v2 shadow ahead of snap by cmd dispatch
    // effects (ds:0x117D sub-sprite mode bytes, ds:0x34/0x956A/B dialog cmd state,
    // ds:0x98DC etc). Task #115 + task #124 — both manifest as same architectural issue.
    uint8_t* s = v2_vm_shadow_ds;
    // orig block 9 tail (eips 0xE4-0xE7): sub_10350, sub_1086f. №59: the
    // 0xDB/0xE1 pair (word_30C14=0 + sub_108c8) moved to the dedicated
    // V2_PHASE_AUDIO_TICK — signaled at eip 0xDB, BEFORE sub_1086f, so the
    // 108c8 mirror runs in orig order (it used to ride this handler, i.e.
    // after the 1086f flip+vsync pair; caught by the M2 golden trace).
    // NO sub_10130 in this block — previously v2 had v2_vsync_wait_10130(s) here, removed
    // for orig parity (orig does NOT call sub_10130 in this phase).
    // sub_10350: level transition check (eip 0x00E4) — F10/ALT+X/ALT+Q.
    // Structure splits into two parts:
    //   PART A: SDL spec_state OR's (mirrors orig seg000 lines 2560-2563 SDL
    //   adapter that writes byte_31690/31684/31679/3165C from sdl_spec_get).
    //   These must run in BOTH default and V2_ONLY modes — orig writes them
    //   to real DS in test mode, shadow MUST mirror to avoid divergence
    //   at ds:0x91B0/0x91A4/0x9199/0x917C. Gated by word_2A66F == 0 (matches
    //   orig sub_10350 entry test at eip 0x350; if cmd queue non-empty, skip).
    //
    //   PART B: F10/ALT+X/ALT+Q detection + inline sub_103ca/sub_104a1 path.
    //   ONLY run in V2_ONLY mode. In test mode orig drives this via main
    //   loop sub_10350 → sub_103ca → sub_104a1 → PW_ENTRY signal mirrored
    //   by v2_pw_pre_loop. Inline duplicate in default would write shadow
    //   states that orig didn't (or differently) → DS-DIFF cascade.
    if (v2gs(s).cmd_write() == 0) {
#ifdef V2_ONLY
        // PART A (V2_ONLY only): direct snap mirror. In test mode the inline
        // v2_spec_ors_mirror_10350 (called from orig sub_10350) is the sole
        // shadow updater for these bytes — it shares orig's word_2a66f gate, so
        // shadow stays in lockstep with real (both update or both stay sticky
        // from sub_108c8 OR-in). Running PART A unconditionally would update
        // shadow even when orig skipped → divergence at 0x91A4 etc.
        v2gs(s).key_f10_b(sdl_spec_get(DS_KEY_F10));
        V2_WRITE_91A4_SHAD(sdl_spec_get(DS_KEY_ALT), "v2:V2_ONLY:PART_A");
        v2gs(s).key_x_b(sdl_spec_get(DS_KEY_X));
        v2gs(s).key_q_b(sdl_spec_get(DS_KEY_Q));
#endif
#ifdef V2_ONLY
        // PART B (V2_ONLY only): detect F10/ALT+X/ALT+Q and drive quit-prompt.
        //
        // Orig flow (seg000:2589-2634):
        //   F10=1 OR (ALT+X) OR (ALT+Q) → loc_10374 →
        //     if word_288AC==0x8000 || byte_2AAAF&8: loc_10E35 (QUIT to DOS)
        //     else: loc_10389 → sub_103ca → sub_104a1 (password screen) →
        //           post-loop check word_28814 & 2 → if set, loc_10E35.
        //
        // V2 has canonical helpers v2_pw_pre_loop / v2_pw_iter_body /
        // v2_pw_post_loop that mirror sub_103ca + sub_104a1. The ESC path
        // uses them correctly. F10 path MUST use same — earlier
        // inline impl had broken loop body (no render calls) → menu invisible,
        // music_play looped (field-reported bug).
        bool trigger = false;
        if (v2gs(s).key_f10_b() == 1) trigger = true;
        else if (v2gs(s).key_alt_b() == 1) {
            if (v2gs(s).key_x_b() == 1 || v2gs(s).key_q_b() == 1) trigger = true;
        }
        if (trigger) {
            if (v2gs(s).game_mode_ac() == 0x8000 || (v2gs(s).level_flags_b() & 8)) {
                // 037C / 0386 JMP loc_10E35: the direct quit to DOS — the attract/title F10 (synth_title_f10
                // ends here; 2026-09-06: the wide canon had no golden for it). The chain is listed at
                // v2_quit_to_dos_10e35.
                v2_quit_to_dos_10e35(s);
            } else {
                // loc_10389 path: password screen via canonical helpers.
                // v2_pw_pre_loop detects F10 path internally via shadow
                // [0x91B0/A4/99/7C], runs sub_103ca setup
                // (palette clear, text/glyphs draw, password chars, prelude).
                bool need_save = !(v2gs(s).pal_shade_r_b() | v2gs(s).pal_shade_g_b() | v2gs(s).pal_shade_b_b());
                v2_pw_pre_loop(s);
                for (int safety = 10000; safety > 0; safety--) {
                    if (need_quit) break;
                    if (v2_pw_iter_body(s)) break;
                    v2_do_render();
                    SDL_Delay(16);
                }
                v2_pw_post_loop(s);
                if (need_save) {
                    // sub_14590: orig JMP from loc_103b7 eip 0x3C6 (F10 path
                    // where sub_1450b ran). Clear palette transform + restore
                    // default via sub_10e99. Same as the ESC path.
                    v2gs(s).pal_shade_r_b(0); v2gs(s).pal_shade_g_b(0); v2gs(s).pal_shade_b_b(0);
                    v2gs(s).pal_flags_b(v2gs(s).pal_flags_b() & (0xFE));
                    if (v2gs(s).pal_flags_b() == 0)
                        v2gs(s).pal_src_ptr(DS_PAL_SRC);
                    { static int _lr=-1; if(_lr<0) _lr=getenv("V2_LADDER_TRACE")?1:0;
                      if(_lr){ fprintf(stderr, "LADDER[f%d] req4-set @site6\n", v2_dbg_pre_vm_iter);} }
                    v2gs(s).pal_req(4);
                    v2_pal_correct_10e99(s);
                }
                // Post-loop: check word_28814 & 2 → loc_10E35 (Y in quit prompt
                // sets this bit → "Quit to DOS").
                // The chain is listed at v2_quit_to_dos_10e35 (level5/level6 end here; 2026-09-06: the only
                // quit site that had no golden dump — the HEADLESS+V2_ONLY wide canon lost the goldens of
                // level5/level6/synth_title_f10, the dual-run judge reaches its dump through the orig side).
                if (v2gs(s).frame_flags() & 2) v2_quit_to_dos_10e35(s);   // 0418 JMP loc_10E35: the quit to DOS
                // else: continue gameplay (user pressed N — return to game).
            }
        }
#endif  // V2_ONLY closes PART B (F10 → canonical pw helpers)
    }  // closes if (*(uint16_t*)(s + 0x218F) == 0) — gating for spec ORs and PART B
    // sub_1086f (orig eip 0xE7): drives shadow cmd queue dispatch.
    // Test mode: per-iter PRE_SUB_1086F barrier fires from orig sub_1086f
    //   loop top (seg000.cpp eip 0x873), v2 mirror runs one iter at a time.
    // V2_ONLY: orig main loop doesn't exist → mirror sub_1086f's outer loop
    //   locally. Each iter calls v2_cmd_loop_1086f which does one cmd
    //   dispatch OR final cleanup (mirrors orig loop+loc_108a5). Viking switch
    //   wait (bit 4 case) is handled inside v2_cmd_loop_1086f under
    //   #ifdef V2_ONLY (loops v2_run_viking_switch_loop until input).
#ifdef V2_ONLY
    {
        while (!need_quit) {
            uint16_t bx_read  = v2gs(s).cmd_read();
            uint16_t bx_write = v2gs(s).cmd_write();
            bool was_empty = (bx_read == bx_write);
            v2_cmd_loop_1086f(s);  // one cmd dispatch OR cleanup
            if (was_empty) break;        // cleanup case → exit drain loop
        }
    }
#endif
    // PSNAP compare at END of body — fixes task #115/#124.
    //
    // Orig timeline:
    //   eip 0x00D8: sub_16775 → snap RENDER3_END (idx 8) captured here
    //   eip 0x00DB: word_30C14 = 0
    //   eip 0x00E1: sub_108c8
    //   eip 0x00E4: sub_10350
    //   eip 0x00E7: sub_1086f (CMD DISPATCH, fires PRE_SUB_1086F barriers per iter)
    //   line 2097: snap POST_FLIP3_END (idx 9) captured here
    //   line 2142: signal POST_FLIP3 fires
    //
    // v2 timeline:
    //   v2_phase_render3 (RENDER3 signal handler) — runs pass 3 render
    //   PRE_SUB_1086F barriers (fired by orig during sub_1086f) — v2 mirrors per cmd
    //   v2_phase_post_flip3 ENTRY (POST_FLIP3 signal handler) — body runs:
    //     word_30C14 = 0, sub_108c8 mirror, sub_10350 mirror (PART A/B V2_ONLY only),
    //     V2_ONLY drain loop (skipped in test mode — orig drove via barriers).
    //
    // After body completes, v2 shadow = orig state at orig line 2097 (POST_FLIP3_END snap).
    // Compare here, NOT at body entry (where shadow != either snap cleanly).
    v2_compare_phase_snap(V2_PSNAP_POST_FLIP3_END, "v2_phase_post_flip3 (end)");
}

void v2_phase_frame_end(uint16_t ds_val) {
    if (!v2_frame_active) return;
    v2_frame_active = false;
    // Per-frame divergence + stuck-state verify (gameplay-level only)
    v2_frame_end_verify();
    // UX stage 8 step 3: the lockstep's proof — every client hashes its DS at
    // the same point of the same frame; the host compares (V2-NET-DESYNC).
    if (v2_net_active() && v2_net_synced()) v2_net_send_hash(v2_dbg_pre_vm_iter, v2_ds_hash(v2_vm_shadow_ds));

    // End-of-frame level transition check.
    // Verified with seg000 lines 122-146 (eip 0x00F7..0x012D, loc_100f7).
    // Original: after pass 3, check transition conditions:
    //   1. word_2AA8D < 0x25 (not a special level)
    //   2. word_286E2 != 0 (transition requested by VM)
    //   3. byte_3168B == 1 (all dead → restart) or byte_3168C == 1 (level complete → advance)
    //   If byte_3168B: next_level = max(current - 1, 0); OR word_28814, 1
    //   If byte_3168C: OR word_28814, 1 (next_level set by VM)
    //   Then JMP loc_1001E to restart outer loop (sub_10138 sees bit 0 and handles transition).
    {
        uint8_t* s = v2_vm_shadow_ds;
        int16_t level = (int16_t)v2gs(s).level(); // word_2AA8D
        // Ensure shadow word_286E2 stays set in --debug mode after level reloads
        // (sub_11080 wipes it). Mirrors what orig startup did once at boot.
        if (g_debug_mode) v2gs(s).flag_202(1);
        // #104 dev: the F5/F6 cheats also work on LVX extra slots (48+) —
        // they are regular gameplay levels past the 0x25 scene boundary.
        // Debug-build behavior only (the whole block is word_286E2-gated).
        if (level < 0x25 || v2_lvx_find((uint16_t)level)) {
            uint16_t w286e2 = v2gs(s).flag_202(); // word_286E2 (debug build flag)
            if (w286e2 != 0) {
                // Match orig structure (seg000:2159-2183): F5 OR'd first, ONLY if
                // F5 didn't fire is F6 OR'd inside loc_10121. Previous v2 ORed both
                // unconditionally → when F5 pressed AND F6 SDL state=1, v2 set
                // shadow[0x91AC]=1 but orig never touched real[0x91AC] (skipped F6
                // OR via JNZ from F5 path) → divergence at FIRST MISMATCH.
                v2gs(s).spec_key_f5_b(sdl_spec_get(0x91AB));  // SDL F5 — exact orig INT9
                if (v2gs(s).spec_key_f5_b() == 1) { // byte_3168B == 1 (F5: prev level)
                    v2gs(s).spec_key_f5_b(0); // SDL port: clear byte (no INT 9 KEYUP path)
                    v2gs(s).frame_flags(v2gs(s).frame_flags() | (1)); // OR word_28814, 1
                    int16_t ax = level;
                    ax -= 1; // DEC ax
                    if (ax < 0) ax = 0;
                    v2gs(s).level_load((uint16_t)ax); // MOV word_2AAA9, ax
                } else {
                    // loc_10121: F5 didn't fire → check F6 (orig line 2177)
                    v2gs(s).spec_key_f6_b(sdl_spec_get(0x91AC));  // SDL F6 — exact orig INT9
                    if (v2gs(s).spec_key_f6_b() == 1) { // byte_3168C == 1 (F6: next level)
                        v2gs(s).spec_key_f6_b(0); // SDL port: clear byte (no INT 9 KEYUP path)
                        v2gs(s).frame_flags(v2gs(s).frame_flags() | (1)); // OR word_28814, 1
                        // word_2AAA9 already set by VM (next level destination)
                    }
                }
            }
        }
    }

    v2_vm_verify_object_consistency(v2_vm_shadow_ds);
    v2_vm_verify_page_state(v2_vm_shadow_ds);
    v2_vm_verify_object_refs(v2_vm_shadow_ds);
#ifdef V2_RENDER_FROM_SHADOW
    v2_vm_in_frame = false;
#endif
}

// ============================================================================
// V2 blocking-loop mirror functions
// ----------------------------------------------------------------------------
// orig has 4 blocking loops (loc_10169 viking switch, loc_11c1f pause,
// loc_104c3 transition text, sub_1041c password) which spin reading input
// until user makes a choice. Each iteration of the orig loop calls one of
// these mirror functions via v2_signal_phase, so v2 stays in lock-step:
// each signal = one full iteration of the loop body.
//
// Per-iteration sync model:
//   1. orig calls sub_12352 → updates v2_input_snapshot atomic
//   2. orig calls v2_signal_phase(LOOP_PHASE) — synchronous, blocks until v2 done
//   3. v2 mirror reads snapshot, runs its own sub_12352 logic (sets shadow input),
//      checks exit condition, runs palette+render if not exiting
//   4. signal returns; orig continues with its own test/palette/render
//   5. both end the iteration with same DS state → verify clean
//
// In V2_ONLY mode there is no orig signaling — the equivalent v2 pre_vm code
// drives its own spin loop calling these helpers (TODO: wire up V2_ONLY path).
// ============================================================================

// V2_PHASE_VIKING_SWITCH_LOOP handler — one iteration of orig sub_10138 loc_10169.
// orig body (eip 0x0169..0x018F):
//   sub_12352
//   test word_28898, 0xC0C0   ; if any bit set → exit loop
//   jnz loc_10191
//   sub_101be                  ; palette anim DEC
//   sub_16775; sub_10130; sub_108c8   ; sub-frame 1
//   sub_16775; sub_10130; sub_108c8   ; sub-frame 2
//   sub_16775; sub_10130              ; sub-frame 3 (no sub_108c8 on third)
//   jmp loc_10169
//
// The AND ~4 from loc_10164 is done idempotently here to handle V2_ONLY entry
// (where pre_vm doesn't pre-clear the bit).
// Returns true if exit triggered (input flag detected after first sub_12352),
// false if iteration continued (palette anim + 3 page flips). V2_ONLY outer
// loop uses the return value — cannot check ds:0x3B8 after return because
// the loc_10191 second sub_12352 resets it to 0.
// #180: one "tick" per blocking wait-loop iteration. (1) Advance the game-loop
// frame counter — the main loop bumps v2_dbg_pre_vm_iter once per frame in
// v2_phase_frame_begin, but blocking loops (viking-switch / pause / quit-prompt)
// never reach FRAME_BEGIN so it froze there. The input recorder tags key edges
// with this counter (at the game read-frame) and the replay gates events by it; a
// frozen counter meant a key recorded inside a wait-loop was tagged at a frame the
// replay's frozen counter never reached → deadlock, AND multi-step menu sequences
// (e.g. ALT+X opens the Yes/No quit prompt, then ENTER confirms) collapsed onto one
// frame so the steps couldn't be replayed apart. (2) HEADLESS: enforce --max-frames
// here too, so a wait-loop that has run out of replay input still terminates at the
// budget instead of spinning forever (the main-loop max-frames check is never
// reached while blocked). Called by BOTH the test-mode phase handlers and the
// V2_ONLY inline spins → record and replay step through menus with identical
// per-iteration counts.
static inline void v2_blocking_loop_tick(const char* site) {   // site: the loop mirror, for V2_DRAIN_LOG
    v2_dbg_pre_vm_iter++;
    // №52: replay events must keep flowing INSIDE blocking loops too. #59
    // moved the drain onto sdl_spec_snapshot_take (FRAME_BEGIN) — but a
    // blocking loop never reaches FRAME_BEGIN, so due events piled up
    // undrained, input_keys stayed frozen and BOTH sides (orig per-iter
    // 12352 reads the same input_keys global) waited until max-frames.
    // Every scenario whose replay tail crossed such a loop "passed" in
    // silence (no compares ran past the freeze). Same game thread as the
    // snapshot drain — the #59 race-free invariant holds.
    // V2_DRAIN_LOG tags the events this tick delivers "loop" (v2_input_recorder.cpp): a
    // recording made by the game build before the read-then-tick order of these loops
    // lands such an event one iteration later now — the tag tells which ones to move.
    { static int on = -1; if (on < 0) on = getenv("V2_DRAIN_LOG") ? 1 : 0;
      if (on) fprintf(stderr, "LOOPTICK f=%d %s\n", v2_dbg_pre_vm_iter, site); }   // the counter this tick produced
    v2_replay_drain_in_loop = true; v2_replay_drain_site = site;
    v2_replay_drain_to_state();
    v2_replay_drain_in_loop = false; v2_replay_drain_site = nullptr;
    // #61 native AIL: the DOS INT8 kept ticking through blocking loops —
    // pump the (frame-based) verify-pair sequencer here too; in V2_ONLY this
    // is the audible instance.
    v2_nopl_pump();
#ifdef HEADLESS
    headless_check_exit();
#elif defined(V2_ONLY)
    // the windowed game build: the same deterministic stop inside the blocking loops
    if (g_v2only_max_frames > 0 && v2_dbg_pre_vm_iter >= g_v2only_max_frames) v2_only_clean_exit("max-frames");
#endif
}

bool v2_run_viking_switch_loop(uint8_t* shadow) {
    // sub_12352 (input): test mode → INPUT_UPDATE signal already updated.
    // V2_ONLY → drive ourselves — BEFORE the tick: the orig reads (loc_10169 sub_12352)
    // and only then signals V2_PHASE_VIKING_SWITCH_LOOP, whose mirror body ticks the
    // frame counter and drains the frame-tagged replay; a tick before the read handed
    // a replay press to this iteration's read, one iteration earlier than the orig's
    // world (the replay-drain DS divergence between the builds, 2026-09-11).
#ifdef V2_ONLY
    v2_read_input_12352_iter(shadow);
#endif
    v2_blocking_loop_tick("switch");
    // Clear word_28814 bit 4 (idempotent — orig does AND ~4 once at loc_10164)
    v2gs(shadow).frame_flags(v2gs(shadow).frame_flags() & (0xFFFB));

    // test word_28898 (DS:0x03B8 = ds_seg + 0x28898 - 0x284E0 = 0x3B8) & 0xC0C0
    uint16_t edges_c0c0 = v2gs(shadow).input_edges();
    if (g_v2_coop_players > 1) {
        // UX stage 8 step 2: the loop runs inside the talker's execution (its
        // getter would hand back the talker's player only) — the DS word OR
        // the edges of players 2..3: any player turns the page
        edges_c0c0 = *(const uint16_t*)(shadow + DS_INPUT_EDGES);
        for (int k = 1; k < g_v2_coop_players; k++) edges_c0c0 |= g_coop.p[k].edges;
    }
    if (edges_c0c0 & 0xC0C0) {
        // loc_10191: exit loop. orig does JMP sub_12352 (one more input read).
#ifdef V2_ONLY
        v2_read_input_12352_iter(shadow);
#endif
        return true;   // signal exit
    }

    // sub_101be: palette animation DEC pass (writes ds:[7EFE] = 2 if loop ran)
    // ROOT-CAUSE diag: tag this callsite (viking switch loop, mirror of eip 0x0174).
    { static int _vc = 0; _vc++;
      if (v2gs(shadow).pal_anim_en_b() != 0 && _vc <= 300) {
        fprintf(stderr, "V2-101BE-VSW[#%d] 2583=%02X cnt[0..7]=%02X %02X %02X %02X %02X %02X %02X %02X\n",
            _vc, v2gs(shadow).pal_anim_en_b(),
            v2gs(shadow).pal_anim_timer_bytes()[0], v2gs(shadow).pal_anim_timer_bytes()[1], v2gs(shadow).pal_anim_timer_bytes()[2], v2gs(shadow).pal_anim_timer_bytes()[3],
            v2gs(shadow).pal_anim_timer_bytes()[4], v2gs(shadow).pal_anim_timer_bytes()[5], v2gs(shadow).pal_anim_timer_bytes()[6], v2gs(shadow).pal_anim_timer_bytes()[7]);
      }
    }
    v2_pal_ui_cycle_101be(shadow);

    // 3× sub-frame. orig (eips 0x0177..0x018C) is asymmetric:
    //   eip 0x0177 sub_16775+swap, 0x017A sub_10130, 0x017D sub_108c8
    //   eip 0x0180 sub_16775+swap, 0x0183 sub_10130, 0x0186 sub_108c8
    //   eip 0x0189 sub_16775+swap, 0x018C sub_10130   (no sub_108c8 in third!)
    // orig m2c port inserts v2_swap_render_buf at each sub_16775 site — mirror.
    v2_page_flip_16775(shadow); v2_swap_render_buf();  // sub-frame 1
    v2_vsync_wait_10130(shadow);
    v2_audio_tick_108c8(shadow);
    v2_page_flip_16775(shadow); v2_swap_render_buf();  // sub-frame 2
    v2_vsync_wait_10130(shadow);
    v2_audio_tick_108c8(shadow);
    v2_page_flip_16775(shadow); v2_swap_render_buf();  // sub-frame 3 (audio omitted to match orig)
    v2_vsync_wait_10130(shadow);
    return false;  // continue looping
}

// sub_102ad: level-transition trigger — [3CC]<0 && [3B6]&0x1000: mode 0x8000
// → per-level dispatch (0x2B: [3B6]==0xFFFF-gate, 0x2C, 0x2D, 0x2E, else
// table walk at [288B4]/[si+DS_TRANSITION_LEVEL_TBL]); 0x8002 → reload
// current level; anything else negative → queue the 0x1000/0xFFFF command
// pair, bump the head, set 0x8002 and reload. All taken paths end with
// [340] |= 1.
// sub_1041c gate (eips 0x41C..0x439): password/quit screen trigger — active
// viking selected, no transition bits, ESC edge pressed, cmd buffer empty.
// The open-gate tail (DAC 3 blank + shading check + sub_1450b/1047c/14590
// chain into the blocking pw loop) is class L — verified live via the
// V2_PHASE_PW_* machinery; this predicate is the diffable prefix.
static bool v2_pw_gate_1041c(const uint8_t* s) {
    return v2gs(s).active_vk_sel_b() != 0 &&                       // byte_2AA9A
           (v2gs(s).frame_flags() & 3) == 0 &&    // word_28814 & 3
           (v2gs(s).input_edges() & 0x1000) != 0 && // word_28898 ESC
           v2gs(s).cmd_write() == 0;        // word_2A66F
}

void v2_transition_kick_102ad(uint8_t* s) {
    int16_t ac = (int16_t)v2gs(s).game_mode_ac();
    if (ac >= 0) return;
    if (!(v2gs(s).input_keys() & 0x1000)) return;
    uint16_t ac_u = (uint16_t)ac;
    if (ac_u == 0x8000) {
        uint16_t level = v2gs(s).level();
        // #113 demo interludes: ESC during the scene demo = skip the scene.
        // DS_LEVEL_LOAD already carries the scene head's next level (the
        // stripe decompression wrote it), so stopping the demo and falling
        // into the shared frame_flags|=1 tail transitions straight there.
        if (v2_lvx_demo_cid(level)) {
            v2gs(s).game_mode_ac(0);
        } else if (level == 0x2B) {
            if (v2gs(s).input_keys() != 0xFFFF) {
                v2gs(s).game_mode_ac(1);
            } else {
                v2gs(s).level_load(0);
                v2gs(s).active_viking(0);
                v2gs(s).game_mode_ac(0);
            }
        } else if (level == 0x2C) {
            v2gs(s).active_viking(0);
            v2gs(s).game_mode_ac(0);
        } else if (level == 0x2D) {
            v2gs(s).game_mode_ac(1);
        } else if (level == 0x2E) {
            v2gs(s).level_load(0x27);
            v2gs(s).game_mode_ac(0);
        } else {
            uint16_t si = v2gs(s).hud_sel_si();
            si += 2;
            uint16_t ax = *(uint16_t*)(s + si + DS_TRANSITION_LEVEL_TBL);
            if (ax == 0xFFFF) si = 0;
            v2gs(s).hud_sel_si(si);
            v2gs(s).level_load(0x27);
            v2gs(s).game_mode_ac(0);
        }
    } else if (ac_u == 0x8002) {
        v2gs(s).level_load(v2gs(s).level());
    } else {
        uint16_t bx = v2gs(s).obj_queue_head();
        *(uint16_t*)(s + (uint16_t)(bx + DS_TRANSITION_CHUNK_BUF)) = 0x1000;
        *(uint16_t*)(s + (uint16_t)(bx + 0x2195)) = 0xFFFF;
        v2gs(s).obj_queue_head_ref() += 2;
        v2gs(s).game_mode_ac(0x8002);
        v2gs(s).level_load(v2gs(s).level());
    }
    v2gs(s).frame_flags(v2gs(s).frame_flags() | (1));
}

// V2_PHASE_PAUSE_ENTRY handler — orig sub_11ba5 BEFORE loc_11c1f
// (eip 0x1bbd..0x1c1c). Initializes pause/inventory state:
//   word_28925 = 0x11           (blink counter)
//   word_28927 = 1               (mode = carrying)
//   sprite [di+0x44D] &= 0xDFFF  (clear bit 13 of viking sprite flags)
//   sprite [di+0x114D] = 2       (sprite mode)
//   word_28923 = computed cursor pos
//   word_28921 = item from slot
//   sub_11f47: word_28929 = 0xFFFF, byte_2892B = 0xFF + proximity bytes
// Without this, v2 starts pause loop in mode 0 → sub_11cbb takes mode 0
// (browsing) handlers while orig is in mode 1 (carrying) → ds:0x441-44B and
// 0x414 diverge over loop iterations.
void v2_run_pause_entry(uint8_t* shadow) {
    // Mirror orig sub_11ba5 eip 0x1bb7-0x1bba: MOV ax, 0; CALL sub_177bb.
    // Plays SFX 0 (pause sound). Allocates handle in shadow's slot 0 (ds:0x990E).
    if (v2gs(shadow).sfx_mute_lobref() == 0) fx::play_sfx_no_audit(shadow, 0);
    // Mirror orig sub_11ba5 eips 0x1bbd..0x1c1c (DS-only writes; render skipped).
    v2gs(shadow).quit_blink(0x11);     // word_28925 = 0x11
    v2gs(shadow).quit_mode(1);         // word_28927 = 1 (mode = carrying)
    // Viking sprite flags update: di = word_288A2, sprite_di = ds:[di+0x1A85].
    {
        uint16_t di = v2gs(shadow).active_viking();                  // word_288A2
        uint16_t sprite_di = *(uint16_t*)(shadow + di + OBJ_SUB_SLOT);
        ObjMem{shadow, (uint16_t)(sprite_di)}.w16(OBJ_SPRITE_FLAGS, (uint16_t)(ObjMem{shadow, (uint16_t)(sprite_di)}.u16(OBJ_SPRITE_FLAGS) & (0xDFFF)));          // clear bit 13
        ObjMem{shadow, (uint16_t)(sprite_di)}.w16(OBJ_DIRTY_MODE, 2);                // sprite mode = 2
    }
    // Mirror orig pause-entry render block (eip 0x1bdd..0x1c00) — full set:
    //   sub_10130, [v2_draw_tiles + v2_draw_sprites + v2_draw_ui +] sub_1de05,
    //   sub_165aa, sub_16661, sub_1406d, sub_1dd9c, [v2_draw_flagged_tiles +]
    //   sub_1c8f1(0xFFFE), [v2_draw_ui +] sub_1e0c7, sub_16775.
    // Inline v2_draw_* calls mirror m2c-added inline render at orig lines 4897/4905/4908.
    v2_vsync_wait_10130(shadow);                         // vsync wait (DECs 0xA39C from prev sub_16775)
    v2_draw_tiles(v2_current_ds_val);             // m2c-inline at line 4897
    v2_draw_sprites(v2_current_ds_val);           // m2c-inline at line 4897
    v2_draw_ui(v2_current_ds_val);                // m2c-inline at line 4897
    v2_bg_latch_1DE05(shadow);                         // sub_1DE05: dirty rect update
    v2_game_loop_post_render(shadow);             // sub_165aa + sub_16661 + sub_1406d
    v2_late_sprites_1DD9C(shadow);                         // sub_1DD9C: sprite scan-out tracking
    v2_draw_flagged_tiles(v2_current_ds_val);     // m2c-inline at line 4905
    v2_dirty_tile_scan_1C8F1(shadow, 0xFFFE);                 // sub_1C8F1(ax=0xFFFE): door rendering
    v2_draw_ui(v2_current_ds_val);                // m2c-inline at line 4908
    v2_glyph_flush_1E0C7(shadow);                         // sub_1E0C7: UI render
    v2_page_flip_16775(shadow);                         // sub_16775: VGA page flip + scroll save (sets 0xA39C=1)
    // Cursor pos: di = word_288A2, si = [di+0x414]; di<<=1; si += di;
    //   word_28923 = si; si <<= 1; word_28921 = [si+0x3E4]
    {
        uint16_t di = v2gs(shadow).active_viking();
        uint16_t si = *(uint16_t*)(shadow + di + (DS_HUD_SEL));
        di <<= 1;
        si += di;
        v2gs(shadow).quit_active(si);                            // word_28923
        si <<= 1;
        v2gs(shadow).hud_blink_field(*(uint16_t*)(shadow + si + (DS_HUD_ITEMS))); // word_28921
    }
    // sub_11f47: viking proximity check (extracted).
    v2_viking_proximity_11f47(shadow);
}

// V2_PHASE_PAUSE_LOOP handler — Phase 3. One iteration of orig sub_11ba5
// loc_11c1f pause loop. Orig body (eip 0x1c1f..0x1c4c):
//   sub_12352 (input) → sub_11cbb (inventory) → PUSHF → sub_11c52 (blink)
//   → sub_11792 (render) → sub_16775 (page flip) → sub_10130 (vsync)
//   → sub_108c8 (sound) → ESC check → POPF/JNC loop
// v2 mirror: sync input + selector blink DS writes. sub_11cbb is complex
// (200+ lines) — mirror exists in v2_game_loop_pre_vm under #if 0, full
// per-iter version is TODO. For test mode + simple pause (just blink
// + ESC exit), this is enough.
// Returns true if pause loop should EXIT (cbb_exit from sub_11cbb OR transition+ESC).
// orig sub_11ba5 loc_11c1f exit: CF set by sub_11cbb STC OR (word_288AC&0x8000 AND
// word_28898&0x1000). JNC loops while CF clear.
bool v2_run_pause_loop_iter_exit(uint8_t* shadow);
void v2_run_pause_loop(uint8_t* shadow) {
    (void)v2_run_pause_loop_iter_exit(shadow);
}
bool v2_run_pause_loop_iter_exit(uint8_t* shadow) {
    // Input read: test mode → INPUT_UPDATE signal already updated.
    // V2_ONLY → drive ourselves — before the tick (the orig reads at loc_11c1f and signals
    // V2_PHASE_PAUSE_LOOP after sub_12352; see v2_run_viking_switch_loop).
#ifdef V2_ONLY
    v2_read_input_12352_iter(shadow);
#endif
    v2_blocking_loop_tick("pause");  // #180: counter + HEADLESS max-frames (see v2_run_viking_switch_loop)
    // Per orig loc_11c1f iter (eip 0x1c1f..0x1c4c):
    //   sub_12352 → sub_11cbb → sub_11c52 → sub_11792 → sub_16775 → sub_10130
    //   → sub_108c8 → sub_12d72 (if word_288AC bit15 set).
    // ALL must be mirrored — orig calls these per-iter, shadow must too or DS diverges.
    bool cbb_exit = v2_pause_items_11cbb(shadow);            // item interaction (ds:0x441-44B)
    bool esc_quit = false;
    v2_selector_blink_11c52(shadow);                            // selector blink DEC
    v2_hud_update_11792(shadow);                            // HUD update: healthbar/item/selector/portrait
    v2_page_flip_16775(shadow);                            // page flip (sets 0xA39C=1, 0x92EE pan)
    v2_vsync_wait_10130(shadow);                            // vsync wait (DECs 0xA39C to 0)
    v2_audio_tick_108c8(shadow);                            // audio handler (mute toggles + ALT)
    // sub_12d72: transition tick (only if word_288AC bit 15 set — JNZ from TEST 0x8000)
    if (v2gs(shadow).game_mode_ac() & 0x8000) {
        // sub_12d72 (mirror from the v2_game_loop_pre_vm body)
        int16_t ax = (int16_t)v2gs(shadow).game_mode_ac();
        if (ax == (int16_t)0x8000 || ax == (int16_t)0x8002) {
            if (v2gs(shadow).input_keys() & 0x1000) {
                v2gs(shadow).scratch_3ce(0xFFFF);
                v2gs(shadow).scratch_3d0(0xFFFF);
            }
            if (v2gs(shadow).scratch_3ce() != 0) {
                v2gs(shadow).scratch_3ce((uint16_t)(v2gs(shadow).scratch_3ce() - 1));
                v2gs(shadow).input_accum(v2gs(shadow).input_accum() | v2gs(shadow).scratch_3d0());
            } else {
                uint16_t bx = v2gs(shadow).obj_queue_head();
                v2gs(shadow).input_accum(*(uint16_t*)(shadow + bx + DS_OBJ_QUEUE_HEAD));
                v2gs(shadow).scratch_3d0(*(uint16_t*)(shadow + bx + DS_OBJ_QUEUE_HEAD));
                uint16_t cnt = *(uint16_t*)(shadow + bx + DS_TRANSITION_CHUNK_BUF);
                v2gs(shadow).scratch_3ce(cnt - 1);
                v2gs(shadow).obj_queue_head(bx + 4);
            }
        }
        // orig eip 0x1c40-0x1c4a: TEST word_28898, 0x1000; JZ loc_11c4b; STC.
        // ESC during transition = exit.
        if (v2gs(shadow).input_edges() & 0x1000) { cbb_exit = true; esc_quit = true; }
    }
    // UX stage 10: the console restarts the looping effects when its menu closes on
    // the continue path ($84AC / $EF75) and not on the quit exit ($84A2: $0338 |= 2).
    if (cbb_exit && !esc_quit && v2_snes_sound_enabled()) v2_snes_snd_menu_close();
    return cbb_exit;
}

// ============================================================================
// Password / quit-prompt screen — shared mirror functions.
//
// orig flow (sub_1041c → sub_104a1 → loc_104c3 loop → loc_104ff cleanup):
//   1. sub_1041c trigger checks (Start press) — unchanged in v2
//   2. PRE-LOOP setup (palette + sub_1450b + sub_1047c body + sub_104a1 prelude
//      DS writes + first sub_1E0C7 + sub_16775)
//   3. LOOP body per iter (3× word_3287c=1+sub_10130 + sub_1DE05 + sub_12352
//      input + sub_10555 selector blink + sub_105cb Y/N exit check)
//   4. POST-LOOP cleanup (post-loop sub_12352 + word_28814 |= 2 if Y +
//      double render pass + sub_12816 glyph clear + optional sub_14590)
//
// Each step has shared helper. Test mode: orig signals PW_ENTRY (step 2),
// TRANSITION_TEXT per iter (step 3), PW_EXIT (step 4) and v2 mirrors. V2_ONLY:
// v2_phase_pre_vm calls all three inline (no orig signals). NO logic
// duplication — only the dispatch differs (signals vs inline spin).
// ============================================================================

// Per-iter exit reason captured by v2_pw_iter_body — read by v2_pw_post_loop
// to decide whether to set word_28814 |= 2 (Y / quit-to-DOS confirmation).
// v2 game thread is single-threaded, so static is sufficient.
static uint16_t v2_pw_last_exit_ax = 0;
static bool v2_pw_last_exit_valid = false;
// Tracks whether v2_pw_pre_loop entered orig's loc_103b7/loc_10469 path and
// called v2_save_game_1450b (sets shadow[0x342/343/344]=8). When true, v2_pw_post_loop
// must mirror orig's JMP sub_14590 cleanup at end-of-flow (clears those bytes
// + re-runs palette transform).
bool v2_pw_did_save_1450b = false;   // non-static: the wave-5 bare-entry wrapper gates it

// Step 2: PRE-LOOP setup. Mirrors orig's pre-sub_104a1 setup, choosing
// between sub_1047c (ESC path, ax=2) and sub_103ca (F10/ALT+X/ALT+Q path,
// ax=3 + 4× password chars).
//
// Two paths reach sub_104a1:
//   1. ESC: sub_1041c → loc_10469 → sub_1450b + sub_1047c. sub_1047c falls
//      through into sub_104a1. Setup uses ax=2 / si=0xF / di=0xC.
//   2. F10/ALT+X/ALT+Q: sub_10350 sets byte_31690/31684/31679/3165C, then
//      loc_10389 → sub_103ca → CALL sub_104a1. Setup uses ax=3 / si=0xD /
//      di=0xC + 4× sub_1241e for password chars.
//
// PW_ENTRY signal fires INSIDE sub_104a1 (eip 0x04A1) — AFTER the path was
// already chosen and setup ran in real DS. We detect the path via shadow
// byte_31690/31684/31679/3165C state (mirrored by PART A in v2_phase_post_flip3).
// sub_10555: quit/password prompt blink tick. DEC [445]; every 16th tick
// ([445]&0xF==0) redraw the highlighted/normal option text (phase from
// [445]&0x10, option from [443]): texts 6/5/4 at si 0x10/0x15/0x16, di 0x0F;
// then 165AA + 1DD9C + 1C8F1(ax=0xFFFF — the ONLY 0xFFFF site) + 1E0C7 +
// the 16775 flip tail (no vsync wait inside).
void v2_pw_blink_10555(uint8_t* shadow) {
    v2gs(shadow).quit_blink((uint16_t)(v2gs(shadow).quit_blink() - 1));            // DEC word_28925
    if ((v2gs(shadow).quit_blink() & 0xF) != 0) return;
    uint16_t si_b, ax_b;
    if (v2gs(shadow).quit_blink() & 0x10) {
        si_b = (v2gs(shadow).quit_active() != 0) ? 0x15 : 0x10;
        ax_b = 6;
    } else {
        if (v2gs(shadow).quit_active() == 0) { si_b = 0x10; ax_b = 5; }
        else { si_b = 0x16; ax_b = 4; }
    }
    v2_text_print_1265b(shadow, ax_b, si_b, 0x0F);        // CALL sub_1265B (dedup — was an inline copy)
    // №53: orig 01A2:0580/0x5B2 call ONLY sub_165aa (no sub_16661/sub_1406d)
    v2_page_rotate_165aa(shadow);              // sub_165AA
    v2_late_sprites_1DD9C(shadow);
    v2_dirty_tile_scan_1C8F1(shadow, 0xFFFF);
    v2_glyph_flush_1E0C7(shadow);
    v2_page_flip_16775(shadow);
}

void v2_pw_pre_loop(uint8_t* shadow) {
    // Detect F10/ALT+X/ALT+Q (quit-prompt path) vs ESC (pause path) via shadow
    // spec-state bytes. Match orig sub_10350 logic (seg000.cpp lines 2564-2570):
    //   F10 alone:    byte_31690 == 1
    //   ALT+X:        byte_31684 == 1 && byte_31679 == 1
    //   ALT+Q:        byte_31684 == 1 && byte_3165c == 1
    bool is_quit_path = (v2gs(shadow).key_f10_b() == 1) ||
                        (v2gs(shadow).key_alt_b() == 1 && v2gs(shadow).key_x_b() == 1) ||
                        (v2gs(shadow).key_alt_b() == 1 && v2gs(shadow).key_q_b() == 1);
    uint16_t ax_first = is_quit_path ? 3 : 2;
    uint16_t si_first = is_quit_path ? 0x0D : 0x0F;

    // Palette source bytes ds:0x7F0B/C/D = 0 (mirror of orig loc_10389 eip
    // 0x396-0x03A3 — both F10 path's sub_10389 AND ESC path's sub_1041c eip
    // 0x448-0x455 do this; ESC path uses word_303eb at ds:0x340B aliasing).
    // Both orig paths also OUT color 3 = (0,0,0) (eip 0x38B / 0x43D).
    v2gs(shadow).pal_src_bset(DS_DAC_R - DS_PAL_SRC, 0); v2gs(shadow).pal_src_bset(DS_DAC_G - DS_PAL_SRC, 0); v2gs(shadow).pal_src_bset(DS_DAC_B - DS_PAL_SRC, 0);
    v2_dac_shadow[9] = 0; v2_dac_shadow[10] = 0; v2_dac_shadow[11] = 0; // shadow DAC (task #22)
   
    // Conditional sub_1450b: orig loc_10389 eip 0x3A8-0x3B3 (F10 path) and
    // sub_103ca eip 0x45A-0x465 (ESC path) check `byte_28822|28823|28824`. If
    // all 0 → call sub_1450b(4,4,4) which writes ds:0x342/343/344=8, ds:0x7EFD|=1,
    // ds:0x7EFE=4, ds:0x7F00=0x8202, then JMP sub_10e99 (palette transform).
    // Track the call so post_loop can mirror the matching sub_14590 cleanup
    // (orig's JMP sub_14590 at loc_103b7 eip 0x3C6 / loc_10469 eip 0x478).
    v2_pw_did_save_1450b = false;
    if (!(v2gs(shadow).pal_shade_r_b() | v2gs(shadow).pal_shade_g_b() | v2gs(shadow).pal_shade_b_b())) {
        v2_save_game_1450b(shadow, 4, 4, 4);
        v2_pw_did_save_1450b = true;
    }
    // sub_177bb(0) — pause SFX (both paths)
    if (v2gs(shadow).sfx_mute_lobref() == 0) fx::play_sfx_no_audit(shadow, 0);

    // First text call: sub_1047c eip 0x489-0x492 (ax=2) OR sub_103ca eip
    // 0x03D7-0x03E0 (ax=3). Both go through loc_124a9 which calls sub_12515,
    // sub_12529, sub_12549, sub_12388, loc_124c5.
    v2_text_lookup_12515(shadow, ax_first);
    { uint16_t bx_t = v2gs(shadow).text_idx();
      v2_text_dims_12529(shadow, bx_t);
      uint16_t ax_h = v2gs(shadow).scratch_36();
      v2_text_align_12549(shadow, ax_h);
      uint16_t si_t = si_first, di_t = 0x0C;
      v2_text_frame_12388(shadow, si_t, di_t, (uint8_t)ax_h);
      v2_text_render_124c5(shadow, si_t + 1, di_t + 1, bx_t); }

    // Second text call: sub_1047c eip 0x495-0x49E / sub_103ca eip 0x03E3-0x03EC.
    // Both use ax=5, si=0x10, di=0xF via sub_1265b.
    v2_text_print_1265b(shadow, 5, 0x10, 0x0F);

    // F10/quit path only: 4× sub_1241e for saved password chars (sub_103ca
    // eip 0x03EF-0x040A). ESC path doesn't render password chars.
    if (is_quit_path) {
        uint16_t si_pw = 0x12, di_pw = 0x11;
        v2_glyph_put_1241e(shadow, (uint8_t)v2gs(shadow).pw_chars(0), si_pw, di_pw); // word_287F0
        v2_glyph_put_1241e(shadow, (uint8_t)v2gs(shadow).pw_chars(1), si_pw, di_pw); // word_287F2
        v2_glyph_put_1241e(shadow, (uint8_t)v2gs(shadow).pw_chars(2), si_pw, di_pw); // word_287F4
        v2_glyph_put_1241e(shadow, (uint8_t)v2gs(shadow).pw_chars(3), si_pw, di_pw); // word_287F6
    }

    // sub_104a1 prelude: DS writes + first render pair (eip 0x04A1-0x04C0)
    v2gs(shadow).quit_blink(0x11);          // word_28925
    v2gs(shadow).quit_active(1);             // word_28923 = cursor pos
    v2gs(shadow).glyph_dirty_b(1);                            // byte_31A4B
    // №58: orig eip 0x4B4-0x4B9 (PUSHF/CLI; MOV ax,3Fh; OUT 3C9,al ×3; POPF)
    // writes DAC color 3 = white — the index was armed by the OUT 3C8,3 in
    // sub_103ca (0x3D5) / sub_1047c (0x487). Mirror into the shadow DAC.
    v2_dac_shadow[9] = 0x3F; v2_dac_shadow[10] = 0x3F; v2_dac_shadow[11] = 0x3F;
    // m2c-inline at orig 2739: v2_draw_ui before sub_1e0c7
    v2_draw_ui(v2_current_ds_val);
    v2_glyph_flush_1E0C7(shadow);
    v2_page_flip_16775(shadow);
    v2_pw_last_exit_valid = false;
}

// Step 3: ONE iter body (loc_104c3 per-iter): vsync ×3 + sub_1DE05 + sub_12352
// input + sub_10555 selector blink + sub_105cb Y/N+arrow handling. Returns
// true when exit condition met; in that case stores exit_ax in v2_pw_last_exit_ax
// for v2_pw_post_loop to consume.
// sub_105cb: password/quit-screen exit check. Arrow edges 0x200/0x100 move
// the Y/N cursor ([443] DEC/INC bounded 0..1) and reprint the selection via
// sub_1265b (text 4 at (0x16,0x0F) / text 5 at (0x10,0x0F)), [445]=0x11
// blink reload. Exit: Enter (0x8000) → CF=1 ax=[443]; ESC (0x1000) → CF=1
// ax=1; spec-key Y ([9181], live SDL state — the m2c port refreshes the DS
// byte right before the TEST) → CF=1 ax=0; N ([919D]) → CF=1 ax=1; else
// CF=0. The port also consumes the taken Enter/ESC edge from
// (#81: the press_snap consume that was inline in orig sub_105cb is gone
// with the snap itself).
static bool v2_pw_exit_check_105cb(uint8_t* shadow, uint16_t* out_ax) {
    uint16_t ni = v2gs(shadow).input_edges();
    if (ni & 0x200) {
        if (v2gs(shadow).quit_active() != 0) {
            v2gs(shadow).quit_active((uint16_t)(v2gs(shadow).quit_active() - 1));    // DEC word_28923
            v2gs(shadow).quit_blink(0x11);
            v2_text_print_1265b(shadow, 4, 0x16, 0x0F);    // sub_1265b
        }
    }
    if (ni & 0x100) {
        if (v2gs(shadow).quit_active() == 0) {
            v2gs(shadow).quit_active((uint16_t)(v2gs(shadow).quit_active() + 1));    // INC word_28923
            v2gs(shadow).quit_blink(0x11);
            v2_text_print_1265b(shadow, 5, 0x10, 0x0F);    // sub_1265b
        }
    }
    uint16_t exit_ax; bool exit;
    if (ni & 0x8000) { exit_ax = v2gs(shadow).quit_active(); exit = true; }
    else if (ni & 0x1000) { exit_ax = 1; exit = true; }
    else {
        // Y/N: live state read (no snap) — see seg000 sub_105cb note about why.
        v2gs(shadow).spec_key_y_b(sdl_spec_state_get(0x9181));  // SDL Y — live atomic
        if (v2gs(shadow).spec_key_y_b() != 0) { exit_ax = 0; exit = true; }
        else {
            v2gs(shadow).spec_key_n_b(sdl_spec_state_get(0x919D));  // SDL N — live atomic
            if (v2gs(shadow).spec_key_n_b() != 0) { exit_ax = 1; exit = true; }
            else { exit_ax = 0; exit = false; }
        }
    }
    // (#81) the explicit press_snap consume that lived here is gone with the
    // snap itself: the orig post-loop sub_12352 (eip 0x04F1) now kills the
    // edge exactly like DOS, and nothing resurrects it next frame.
    *out_ax = exit_ax;
    return exit;
}

static bool v2_pw_iter_body(uint8_t* shadow) {
    // (the frame-counter tick sits after this iteration's input read below: the orig
    // signals V2_PHASE_TRANSITION_TEXT after its sub_12352 — see v2_run_viking_switch_loop)
    v2gs(shadow).vsync_count(1);            // word_3287C
    v2_vsync_wait_10130(shadow);
    // The orig loc_104c3 iteration draws nothing and flips nothing: sub_16775 ran once before
    // the loop (the box is on the shown page — the sub_1E0C7 mirror recorded its glyph cells,
    // the flip composed them, v2_render_funcs.h page lists) and runs again only inside the blink
    // branch (sub_10555, every 16 iterations). The m2c-inline composition + per-iteration
    // publish that lived here painted a fresh "all active objects" frame every iteration —
    // objects the passes had not drawn appeared, the priority tiles were missing, and the
    // erased sprites of this pass's sub_1DE05 lingered (the TLPT bomb / Olaf-behind-the-column
    // divergence, 2026-09-11). Gone: the display keeps the page of the last flip, as on DOS.
    v2_bg_latch_1DE05(shadow);
    v2gs(shadow).vsync_count(1);
    v2_vsync_wait_10130(shadow);
    v2gs(shadow).vsync_count(1);
    v2_vsync_wait_10130(shadow);
    // sub_12352 (input): test mode → INPUT_UPDATE signal already updated
    // shadow_28896/8/A. V2_ONLY → drive ourselves.
#ifdef V2_ONLY
    v2_read_input_12352_iter(shadow);
#endif
    // The frame-counter tick (counter, frame-tagged replay drain, headless max-frames) after
    // this iteration's read — the orig signals V2_PHASE_TRANSITION_TEXT after its sub_12352,
    // so the test-mode mirror body (this function) always ran after the read; V2_ONLY now
    // reads first too (see v2_run_viking_switch_loop).
    v2_blocking_loop_tick("pw_body");  // #180: counter + HEADLESS max-frames (see v2_run_viking_switch_loop)
    // sub_10555: password blink (extracted).
    v2_pw_blink_10555(shadow);
    // sub_105CB: password exit check (extracted).
    uint16_t exit_ax;
    bool exit = v2_pw_exit_check_105cb(shadow, &exit_ax);
    if (exit) {
        v2_pw_last_exit_ax = exit_ax;
        v2_pw_last_exit_valid = true;
    }
    return exit;
}

// Step 4: POST-LOOP cleanup. Mirrors loc_104f0 (post-loop sub_12352 + word_28814
// toggle if Y) and loc_104ff (double render pass + sub_12816 glyph clear).
// Reads exit_ax stored by v2_pw_iter_body.
static void v2_pw_post_loop(uint8_t* shadow) {
    uint16_t exit_ax = v2_pw_last_exit_valid ? v2_pw_last_exit_ax : 1;
    // After loop: sub_12352 (one more input read).
    // Test mode → INPUT_UPDATE signal already updated shadow input.
    // V2_ONLY → drive ourselves.
#ifdef V2_ONLY
    v2_read_input_12352_iter(shadow);
#endif
    if (exit_ax == 0) v2gs(shadow).frame_flags(v2gs(shadow).frame_flags() | (2));   // OR word_28814, 2
    // UX stage 10: the prompt opened with the console's menu sound (SFX 0 -> $890A + 0xE7);
    // its continue exit restarts the looping effects ($8943), the quit exit (Y) does not.
    if (exit_ax != 0 && v2_snes_sound_enabled()) v2_snes_snd_menu_close();
    // loc_104FF: cleanup renders (orig lines 2779-2807, two iterations of full render block)
    v2gs(shadow).text_fullscreen(1);            // word_31A49 = 1
    v2gs(shadow).ui_throttle(0);            // word_31DBC = 0
    for (int i = 0; i < 2; i++) {
        v2_vsync_wait_10130(shadow);
        // m2c-inline at orig 2784/2797: v2_draw_tiles/sprites/ui before sub_1de05
        v2_draw_tiles(v2_current_ds_val);
        v2_draw_sprites(v2_current_ds_val);
        v2_draw_ui(v2_current_ds_val);
        v2_bg_latch_1DE05(shadow);
        // №53: orig 01A2:0513/0533 call ONLY sub_165aa (no sub_16661/sub_1406d)
        v2_page_rotate_165aa(shadow);
        v2_late_sprites_1DD9C(shadow);
        // m2c-inline at orig 2788/2801: v2_draw_flagged_tiles before sub_1c8f1
        v2_draw_flagged_tiles(v2_current_ds_val);
        v2_dirty_tile_scan_1C8F1(shadow, 0xFFFE);
        // m2c-inline at orig 2792/2804: v2_draw_ui before sub_1e0c7
        v2_draw_ui(v2_current_ds_val);
        v2_glyph_flush_1E0C7(shadow);
        v2_page_flip_16775(shadow);
    }
    v2gs(shadow).text_fullscreen(0);            // word_31A49 = 0
    v2_glyph_list_clear_12816(shadow);                          // sub_12816: clear glyph buffer
    // Orig JMP sub_14590 (loc_103b7 eip 0x3C6 / loc_10469 eip 0x478) after the
    // dialog loop exits. Body at seg000 line 10262+: clears ds:0x342/343/344=0,
    // ds:0x7EFD &= 0xFE, conditional ds:0x7F00 = 0x7F02, ds:0x7EFE=4, then JMP
    // sub_10e99 (palette retransform with shade=0). Only mirror if pre_loop
    // entered the path that called sub_1450b.
    if (v2_pw_did_save_1450b) {
        v2gs(shadow).pal_shade_r_b(0); v2gs(shadow).pal_shade_g_b(0); v2gs(shadow).pal_shade_b_b(0);
        v2gs(shadow).pal_flags_b(v2gs(shadow).pal_flags_b() & (0xFE));
        if (v2gs(shadow).pal_flags_b() == 0)
            v2gs(shadow).pal_src_ptr(DS_PAL_SRC);
        { static int _lr=-1; if(_lr<0) _lr=getenv("V2_LADDER_TRACE")?1:0;
          if(_lr){ fprintf(stderr, "LADDER[f%d] req4-set @site7\n", v2_dbg_pre_vm_iter);} }
        v2gs(shadow).pal_req(4);
        v2_pal_correct_10e99(shadow);
        v2_pw_did_save_1450b = false;
    }
}

// V2_PHASE_PW_ENTRY signal handler — orig calls just before sub_104a1 prelude.
void v2_run_pw_entry(uint8_t* shadow) { v2_pw_pre_loop(shadow); }

// V2_PHASE_PW_EXIT signal handler — orig calls at loc_104ff after loop exit.
void v2_run_pw_exit(uint8_t* shadow) { v2_pw_post_loop(shadow); }

// V2_PHASE_INPUT_UPDATE signal handler — fires from inside orig sub_12352.
// One call per orig sub_12352 → one v2_read_input_12352_iter on shadow → shadow input
// (word_28896/28898/2889A) tracks orig 1:1 across all call sites.
void v2_run_input_update(uint8_t* shadow) { v2_read_input_12352_iter(shadow); }

// V2_PHASE_TRANSITION_TEXT handler — Phase 4. ONE iter of orig sub_104a1
// loc_104c3 quit-prompt loop. Discards iter exit return (orig's sub_105cb
// CF result) — orig's main thread observes it via its own jump; v2's exit
// signal is V2_PHASE_PW_EXIT below.
void v2_run_transition_text_loop(uint8_t* shadow) {
    // One tick per iteration, and it is v2_pw_iter_body's (#180: after this iteration's
    // read, before the blink — the same place the V2_ONLY inline loops tick, so both
    // builds run the same replay clock here). #58 had added a second tick in this
    // handler on the belief that the loop did not bump the counter at all; the body
    // already did, and the test build stepped the counter twice per iteration of the
    // quit prompt / text box (2026-09-12: a frame-tagged event inside the box landed
    // after half the iterations the game build needed, the box blinked every 32
    // counter steps instead of 16, and a max-frames budget was spent twice as fast).
    // The canon recordings that pass through the box were moved onto the single tick
    // (tests/replays, scratch retag.py: outside the box T - red(T), inside T0' + ceil((T-T0)/2)).
    (void)v2_pw_iter_body(shadow);
}

// V2_PHASE_PASSWORD_PROMPT handler — sub_1041c trigger only (no DS writes
// of its own). Loop body handled by V2_PHASE_TRANSITION_TEXT.
void v2_run_password_prompt(uint8_t* shadow) { (void)shadow; }

// ============================================================================
// V2 game thread — barrier-synchronized with original game loop.
// v2 runs in its own thread. seg000 signals each phase via v2_signal_phase().
// Both threads process the same phase simultaneously on different data.
// ============================================================================

static std::mutex v2_barrier_mutex;
static std::condition_variable v2_cv_start, v2_cv_done;
static int v2_pending_phase = -1;    // -1=idle, -2=quit
static bool v2_phase_complete = true;
static uint16_t v2_barrier_ds = 0;
static std::thread v2_game_thread;

// Hang detector: tracks current phase + last progress timestamp
static std::atomic<int> v2_current_phase{-1};       // phase v2 thread is processing right now
static std::atomic<int> v2_last_render_sub{0};      // the last render phase entered: 1..3, 0 from FRAME_BEGIN to render1 (compose.h MOTION EXACT)
// compose.h (the presenter's MOTION EXACT / CAMERA SMOOTH): the sub-frame of the flip being
// captured — the last render phase entered (1..3): a flip in render1..3 carries its own, a flip
// after it (post_flip1..3 flips again for the HUD) the sub-frame whose catch-up step the
// sub-sprites stand at; 0 from FRAME_BEGIN until render1 — a flip of the frame's PRE_VM / VM /
// POST_VM (a blocking loop's, the level load's: the fade-out of the old world, sub_115d2's five,
// the fade-in's 71) shows the objects at the previous frame's end (the integrator has not run)
// and the camera where the frame's render sequence will START (the movers have not run; sub_115d2
// moves it before the fade-in, each of its flips reports the camera as it then stands). Until
// 2026-10-07 the marker kept the previous frame's 3 through those flips; for the sprites 0 and 3
// are the same point (the frame's end), the camera ring needs the difference (compose.cpp
// cam_exact: a sub-frame-0 flip records the PREVIOUS frame's end, the new world's first frame
// found no predecessor otherwise and took its own clamped movement backwards).
int v2_flip_subframe(void) {
    return v2_last_render_sub.load(std::memory_order_relaxed);
}
static std::atomic<uint64_t> v2_last_progress_ms{0}; // last time signal_phase OR phase_complete advanced
static std::thread v2_hang_detector_thread;
static std::atomic<bool> v2_hang_detector_quit{false};

// one phase on the game thread — a frame phase, or a blocking-loop phase of the test build:
// the hang detector's marks, the dispatch, the per-phase verify
static void v2_run_phase(int phase, uint16_t ds) {
        static const char* phase_names[] = {
            "FRAME_BEGIN", "PRE_VM", "VM", "POST_VM",
            "RENDER1", "POST_FLIP1", "RENDER2", "POST_FLIP2",
            "RENDER3", "AUDIO_TICK", "POST_FLIP3", "FRAME_END",
            // Blocking phases:
            "VIKING_SWITCH_LOOP", "PAUSE_LOOP",
            "TRANSITION_TEXT", "PASSWORD_PROMPT", "PRE_SUB_1086F",
            "PW_ENTRY", "PW_EXIT"
        };
        // Track for hang detector
        v2_current_phase.store(phase, std::memory_order_relaxed);
        if (phase == V2_PHASE_RENDER1) v2_last_render_sub.store(1, std::memory_order_relaxed);   // the sub-frame the flips report (v2_flip_subframe)
        else if (phase == V2_PHASE_RENDER2) v2_last_render_sub.store(2, std::memory_order_relaxed);
        else if (phase == V2_PHASE_RENDER3) v2_last_render_sub.store(3, std::memory_order_relaxed);
        else if (phase == V2_PHASE_FRAME_BEGIN) v2_last_render_sub.store(0, std::memory_order_relaxed);   // a flip before render1 is the frame's start (see v2_flip_subframe)
        v2_last_progress_ms.store(SDL_GetTicks(), std::memory_order_relaxed);
        switch (phase) {
            case V2_PHASE_FRAME_BEGIN:  v2_phase_frame_begin(ds); break;
            case V2_PHASE_PRE_VM:       v2_phase_pre_vm(ds); break;
            case V2_PHASE_VM:           v2_phase_vm(ds); break;
            case V2_PHASE_POST_VM:      v2_phase_post_vm(ds); break;
            case V2_PHASE_RENDER1:      v2_phase_render1(ds); break;
            case V2_PHASE_POST_FLIP1:   v2_phase_post_flip1(ds); break;
            case V2_PHASE_RENDER2:      v2_phase_render2(ds); break;
            case V2_PHASE_POST_FLIP2:   v2_phase_post_flip2(ds); break;
            case V2_PHASE_RENDER3:      v2_phase_render3(ds); break;
            case V2_PHASE_AUDIO_TICK:   { v2_phase_audio_tick(ds); break; }
            case V2_PHASE_POST_FLIP3:   v2_phase_post_flip3(ds); break;
            case V2_PHASE_FRAME_END:    v2_phase_frame_end(ds); break;
            // === Blocking phase handlers ===
            // Each runs FULL blocking loop in v2 thread, parallel to orig's own
            // blocking loop. Both spin reading input from shared SDL state, both
            // exit on same input. Verify clean (input_keys/input_keys_v2 atomic).
            case V2_PHASE_VIKING_SWITCH_LOOP: v2_run_viking_switch_loop(v2_vm_shadow_ds); break;
            case V2_PHASE_PAUSE_ENTRY: { v2_run_pause_entry(v2_vm_shadow_ds); break; }
            case V2_PHASE_PAUSE_LOOP:         v2_run_pause_loop(v2_vm_shadow_ds); break;
            case V2_PHASE_TRANSITION_TEXT:    v2_run_transition_text_loop(v2_vm_shadow_ds); break;
            case V2_PHASE_PASSWORD_PROMPT:    v2_run_password_prompt(v2_vm_shadow_ds); break;
            case V2_PHASE_PRE_SUB_1086F:      v2_cmd_loop_1086f(v2_vm_shadow_ds); break;
            case V2_PHASE_PW_ENTRY:           v2_run_pw_entry(v2_vm_shadow_ds); break;
            case V2_PHASE_PW_EXIT:            v2_run_pw_exit(v2_vm_shadow_ds); break;
            case V2_PHASE_INPUT_UPDATE:       v2_run_input_update(v2_vm_shadow_ds); break;
        }
        // Universal per-phase DS verify after each phase completes (skip blocking phases)
        if (phase >= 0 && phase <= V2_PHASE_FRAME_END)
            v2_phase_verify(phase_names[phase]);
        if (phase == V2_PHASE_FRAME_END)
            v2_phase_verify_frame++;

        // Phase done — clear current_phase to signal "idle"
        v2_current_phase.store(-1, std::memory_order_relaxed);
        v2_last_progress_ms.store(SDL_GetTicks(), std::memory_order_relaxed);
}

#ifndef V2_ONLY
// test mode: the phases arrive from the orig thread through the barrier (v2_signal_phase)
static void v2_game_thread_func() {
    while (true) {
        std::unique_lock<std::mutex> lock(v2_barrier_mutex);
        v2_cv_start.wait(lock, []{ return v2_pending_phase != -1; });

        int phase = v2_pending_phase;
        uint16_t ds = v2_barrier_ds;
        lock.unlock();

        if (phase == -2) break; // quit

        v2_run_phase(phase, ds);

        lock.lock();
        v2_pending_phase = -1;
        v2_phase_complete = true;
        v2_cv_done.notify_one();
    }
}
#else
std::atomic<bool> v2_game_thread_done{false};   // the frame loop has left (v2_game_thread_stop waits on it)
// The game build (2026-09-15): the simulation thread runs the frame loop itself — the twelve
// phases of one game frame in the orig's order, no barrier (nothing sits on the other side of
// it here; the blocking loops are inline in the mirrors). Formerly v2_main.cpp's loop signalled
// the phases one by one from the main thread, which now belongs to the SDL events and the
// presenter. The pacing is the vsync waits inside the phases (v2_tick_sleep); the 16 ms sleep
// at the bottom only bounds the spins that flip nothing (menus, idle).
// FRAME DELAY (v2_timing.h): the frame starts late by what the refresh leaves after the frame's own
// work up to render1's flip — measured as an average with a safety of half again, plus the
// presenter's latch margin (the flip must be captured before the presenter latches for that
// refresh) and a millisecond — counted from the last vsync wait's return. A wait that finds its
// vsync already fired (v2_vs_pending) means the flip missed the refresh: the work estimate is
// raised to what that frame took, times 1.5, and decays back through the average.
namespace {
struct FrameDelay { double work1_ema = 0.0; double slept = 0.0; uint64_t start = 0; uint32_t pending_seen = 0; bool active = false; };
FrameDelay g_fd;
void v2_frame_delay_sleep(bool novsync) {
    g_fd.active = false; g_fd.slept = 0.0;
    g_fd.start = SDL_GetPerformanceCounter();
    if (novsync || !v2_options.frame_delay.load()) return;
    const double period = v2_vsync_game_period_ms();
    const uint64_t wake = v2_vs_last_wake.load(std::memory_order_relaxed);
    if (period <= 0.0 || wake == 0) return;
    const double freq = (double)SDL_GetPerformanceFrequency();
    double margin = g_fd.work1_ema * 1.5 + v2_presenter_latch_margin_ms() + 1.0;
    if (g_fd.work1_ema <= 0.0) return;                 // nothing measured yet: no delay
    if (margin > period * 0.75) return;                // the frame's work fills the refresh: no room
    const double target_ms = period - margin;          // after the wake
    for (;;) {
        const double since = (double)(SDL_GetPerformanceCounter() - wake) / freq * 1000.0;
        if (since >= target_ms || need_quit) break;
        const double left = target_ms - since;
        if (left > 1.5) SDL_Delay((Uint32)(left - 1.0)); else SDL_Delay(0);
    }
    const uint64_t now = SDL_GetPerformanceCounter();
    g_fd.slept = (double)(now - g_fd.start) / freq * 1000.0;
    g_fd.start = now; g_fd.active = true;
    g_fd.pending_seen = v2_vs_pending.load(std::memory_order_relaxed);
}
// after render1 (its flip captured, its vsync waited): the work to the flip, the miss check
void v2_frame_delay_note_render1(void) {
    const double freq = (double)SDL_GetPerformanceFrequency();
    const uint64_t flip1 = v2_smooth_last_flip_ticks();
    if (!flip1 || flip1 < g_fd.start) return;          // no flip this frame (a chunk screen's frame without one, a menu)
    const double work1 = (double)(flip1 - g_fd.start) / freq * 1000.0;
    const bool late = g_fd.active && v2_vs_pending.load(std::memory_order_relaxed) != g_fd.pending_seen;
    if (late) { v2_stats.frame_delay_late.fetch_add(1, std::memory_order_relaxed); if (work1 * 1.5 > g_fd.work1_ema) g_fd.work1_ema = work1 * 1.5; }
    else g_fd.work1_ema = g_fd.work1_ema > 0.0 ? g_fd.work1_ema * 0.8 + work1 * 0.2 : work1;
    v2_stats.frame_delay_ms_x100.store((int)(g_fd.slept * 100.0 + 0.5), std::memory_order_relaxed);
    // debug: V2_FRAME_DELAY_TRACE=1 — one line per frame: the sleep, the work to the flip, its average, the miss
    static int tr = -1; if (tr < 0) tr = getenv("V2_FRAME_DELAY_TRACE") ? 1 : 0;
    if (tr) fprintf(stderr, "V2-FDELAY f%d slept=%.2f work1=%.2f ema=%.2f period=%.2f latch=%.2f%s\n", v2_dbg_pre_vm_iter, g_fd.slept, work1, g_fd.work1_ema,
                    v2_vsync_game_period_ms(), v2_presenter_latch_margin_ms(), late ? " LATE" : "");
}
}  // namespace
static void v2_game_thread_func() {
    static const int seq[12] = { V2_PHASE_FRAME_BEGIN, V2_PHASE_PRE_VM, V2_PHASE_VM, V2_PHASE_POST_VM,
                                 V2_PHASE_RENDER1, V2_PHASE_POST_FLIP1, V2_PHASE_RENDER2, V2_PHASE_POST_FLIP2,
                                 V2_PHASE_RENDER3, V2_PHASE_AUDIO_TICK, V2_PHASE_POST_FLIP3, V2_PHASE_FRAME_END };
    const uint16_t ds = 0;
    uint32_t frame_target_ms = SDL_GetTicks();
    const uint32_t FRAME_PERIOD_MS = V2_FRAME_BUDGET_MS;   // v2_timing.h
    // FPS instrumentation (formerly in v2_main.cpp): the work time per frame, the slow-frame
    // warning, the 2 s window stats — FPS-PHASE / FPS-SLOW / FPS-STATS lines
    uint32_t fps_window_start_ms = SDL_GetTicks();
    int fps_frames_in_window = 0; uint32_t fps_work_total_us = 0; int fps_slow_frames = 0;
    // V2_NOVSYNC=1 (diagnostics): no real-time pacing, a replay runs at CPU speed
    static int novsync = -1;
    if (novsync < 0) { const char* e = getenv("V2_NOVSYNC"); novsync = (e && *e == '1') ? 1 : 0; }
    while (!need_quit) {
        v2_frame_delay_sleep(novsync != 0);   // FRAME DELAY: the frame's start close to render1's vsync
        const uint32_t frame_start_ms = SDL_GetTicks();
        uint32_t phase_ms[12] = {0};
        for (int i = 0; i < 12; i++) {
            const uint32_t t = SDL_GetTicks();
            v2_dbg_signal_phase_calls++;
            v2_run_phase(seq[i], ds);
            v2_dbg_phase_complete++;
            phase_ms[i] = SDL_GetTicks() - t;
            if (seq[i] == V2_PHASE_RENDER1) v2_frame_delay_note_render1();
        }
        if (SDL_GetTicks() - frame_start_ms > 30)
            fprintf(stderr, "FPS-PHASE: FB=%u PV=%u VM=%u PoV=%u R1=%u PF1=%u R2=%u PF2=%u R3=%u AT=%u PF3=%u FE=%u total=%u\n",
                    phase_ms[0], phase_ms[1], phase_ms[2], phase_ms[3], phase_ms[4], phase_ms[5],
                    phase_ms[6], phase_ms[7], phase_ms[8], phase_ms[9], phase_ms[10], phase_ms[11],
                    SDL_GetTicks() - frame_start_ms);
        const uint32_t work_end_ms = SDL_GetTicks();
        const uint32_t work_ms = work_end_ms - frame_start_ms;
        fps_work_total_us += work_ms * 1000;
        fps_frames_in_window++;
        if (work_ms > FRAME_PERIOD_MS) {
            fps_slow_frames++;
            fprintf(stderr, "FPS-SLOW: frame_iter=%d work=%ums > budget=%ums\n", v2_dbg_pre_vm_iter, work_ms, FRAME_PERIOD_MS);
        }
        if (work_end_ms - fps_window_start_ms >= 2000) {
            const float avg_work_ms = (float)fps_work_total_us / (float)fps_frames_in_window / 1000.0f;
            const float effective_fps = 1000.0f * fps_frames_in_window / (float)(work_end_ms - fps_window_start_ms);
            fprintf(stderr, "FPS-STATS: window=%ums frames=%d avg_work=%.1fms slow=%d effective_fps=%.1f (target=%.1f)\n",
                    work_end_ms - fps_window_start_ms, fps_frames_in_window, avg_work_ms, fps_slow_frames, effective_fps, 1000.0f / FRAME_PERIOD_MS);
            fps_window_start_ms = work_end_ms; fps_frames_in_window = 0; fps_work_total_us = 0; fps_slow_frames = 0;
        }
#ifdef HEADLESS
        // V2_ONLY+HEADLESS: --max-frames from the loop too (the barrier hook never runs standalone)
        headless_check_exit();
#endif
        // (V2_NOVSYNC: read once above the loop)
        frame_target_ms += FRAME_PERIOD_MS;
        const uint32_t now = SDL_GetTicks();
        if (!novsync && (int32_t)(frame_target_ms - now) > 0) SDL_Delay(frame_target_ms - now);
        else if ((int32_t)(frame_target_ms - now) <= 0) frame_target_ms = now;   // fell behind: no catch-up burst
    }
    v2_game_thread_done.store(true, std::memory_order_release);
}
#endif

// Hang detector — runs on separate thread, checks every 500ms.
// If v2 thread hasn't progressed for >2 sec while in a phase OR 5 sec while
// idle (orig hung), prints diagnostic info.
static void v2_hang_detector_func() {
    static const char* phase_names[] = {
        "FRAME_BEGIN", "PRE_VM", "VM", "POST_VM",
        "RENDER1", "POST_FLIP1", "RENDER2", "POST_FLIP2",
        "RENDER3", "POST_FLIP3", "FRAME_END"
    };
    uint64_t last_warn_ms = 0;
    int64_t last_signal_count = 0;
    int64_t last_complete_count = 0;
    while (!v2_hang_detector_quit.load(std::memory_order_acquire)) {
        SDL_Delay(500);
        uint64_t now = SDL_GetTicks();
        int phase = v2_current_phase.load(std::memory_order_relaxed);
        uint64_t last_prog = v2_last_progress_ms.load(std::memory_order_relaxed);
        uint64_t elapsed = (now > last_prog) ? (now - last_prog) : 0;
        int64_t sig = v2_dbg_signal_phase_calls.load();
        int64_t cmp = v2_dbg_phase_complete.load();
        bool in_phase = (phase >= 0);
        bool sig_advancing = (sig != last_signal_count);
        bool cmp_advancing = (cmp != last_complete_count);
        last_signal_count = sig;
        last_complete_count = cmp;
        // Threshold: 2 sec if v2 stuck in phase, 5 sec if everyone idle (orig stuck)
        uint64_t threshold = in_phase ? 2000 : 5000;
        if (elapsed > threshold && (now - last_warn_ms) > 5000) {
            last_warn_ms = now;
            const char* phase_name = (phase >= 0 && phase <= 10) ? phase_names[phase] : "IDLE";
            uint16_t shadow_25AD = v2gs(v2_vm_shadow_ds).level();
            uint16_t shadow_25BA = v2gs(v2_vm_shadow_ds).active_vk_sel_b();
            uint16_t shadow_A39C = v2gs(v2_vm_shadow_ds).vsync_count();
            uint16_t shadow_218F = v2gs(v2_vm_shadow_ds).cmd_write();
            uint16_t shadow_2B64 = v2gs(v2_vm_shadow_ds).cmd_read();
            uint16_t shadow_445  = *(uint16_t*)(v2_vm_shadow_ds + 0x445);
            fprintf(stderr,
                "V2-HANG-DETECT[%lums elapsed]: phase=%s sig=%lld cmp=%lld sig_adv=%d cmp_adv=%d "
                "shadow lvl=%04X mode=%02X DS_VSYNC_COUNT(vsync)=%04X DS_CMD_WRITE(cmd_buf_wr)=%04X "
                "DS_CMD_READ(cmd_buf_rd)=%04X 0x445(28925)=%04X\n",
                (unsigned long)elapsed, phase_name, (long long)sig, (long long)cmp,
                (int)sig_advancing, (int)cmp_advancing,
                shadow_25AD, shadow_25BA, shadow_A39C, shadow_218F, shadow_2B64, shadow_445);
            fflush(stderr);
        }
    }
}

// BLOCKING-DIAGNOSTIC counters. Public so other code (sub_1797b, sub_10130) can bump.
std::atomic<int64_t> v2_dbg_render_callback_calls{0};
std::atomic<int64_t> v2_dbg_word3287c_dec_calls{0};
std::atomic<int64_t> v2_dbg_sub10130_spins{0};
std::atomic<int64_t> v2_dbg_sub10130_exits{0};
std::atomic<int64_t> v2_dbg_signal_phase_calls{0};
std::atomic<int64_t> v2_dbg_phase_complete{0};

void v2_signal_phase(V2Phase phase, uint16_t ds_val) {
    if (!v2_m2c_base || !myDrawInfo_v2) return;
    v2_dbg_signal_phase_calls++;
    // #88 forensics (V2_PHASE_LOG=1): exact signal order with the frame
    // counter — resolves which world-phase interleaving produced a split.
    {
        static int _pl = -1;
        if (_pl < 0) _pl = getenv("V2_PHASE_LOG") ? 1 : 0;
        if (_pl) {
            // v2_dbg_pre_vm_iter: engine/loop.h
            fprintf(stderr, "PHASE[f%d]: %d\n", v2_dbg_pre_vm_iter, (int)phase);
        }
    }
    {
        std::unique_lock<std::mutex> lock(v2_barrier_mutex);
        v2_barrier_ds = ds_val;
        v2_pending_phase = (int)phase;
        v2_phase_complete = false;
        v2_cv_start.notify_one();
        v2_cv_done.wait(lock, []{ return v2_phase_complete; });
    }
    v2_dbg_phase_complete++;
    // Blocking diagnostic: every 60 FRAME_END signals print all counters.
    // If render_callback_calls or word3287c_dec stops growing → render thread blocked.
    // If signal_phase_calls > phase_complete by a lot → v2 thread blocked.
    // If sub10130_spins grows but exits doesn't → word_3287c not being DEC'd → render thread issue.
    static int fe_count = 0, diag_en = -1;
    if (diag_en < 0) diag_en = getenv("V2_BLOCK_DIAG") ? 1 : 0;
    if (diag_en && phase == V2_PHASE_FRAME_END && ++fe_count % 60 == 0) {
        fprintf(stderr,
          "V2-BLOCK-DIAG[%d frame_ends]: render_callback=%lld word3287c_dec=%lld "
          "sub10130: spins=%lld exits=%lld | signal_phase=%lld phase_complete=%lld\n",
          fe_count,
          (long long)v2_dbg_render_callback_calls.load(),
          (long long)v2_dbg_word3287c_dec_calls.load(),
          (long long)v2_dbg_sub10130_spins.load(),
          (long long)v2_dbg_sub10130_exits.load(),
          (long long)v2_dbg_signal_phase_calls.load(),
          (long long)v2_dbg_phase_complete.load());
    }
}

void v2_game_thread_start() {
    v2_game_thread = std::thread(v2_game_thread_func);
    v2_hang_detector_thread = std::thread(v2_hang_detector_func);
    // atexit detach: иначе при exit() из самого v2_game_thread (например
    // exit(1) в trace_compare на divergence) static destructor видит
    // joinable thread → std::terminate. Detach снимает joinable bit.
    static bool atexit_registered = false;
    if (!atexit_registered) {
        atexit_registered = true;
        std::atexit([]() {
            v2_hang_detector_quit.store(true, std::memory_order_release);
            if (v2_game_thread.joinable()) v2_game_thread.detach();
            if (v2_hang_detector_thread.joinable()) v2_hang_detector_thread.detach();
        });
    }
}

void v2_game_thread_stop() {
#ifdef V2_ONLY
    // the frame loop leaves on need_quit at its next frame boundary, or the game thread exits
    // the process itself from inside a wait (v2_nopl_pump's choke → v2_only_clean_exit): give
    // it a moment, then let it go
    need_quit = true;
    for (int i = 0; i < 200 && !v2_game_thread_done.load(std::memory_order_acquire); i++) SDL_Delay(10);
    if (v2_game_thread_done.load(std::memory_order_acquire)) { if (v2_game_thread.joinable()) v2_game_thread.join(); }
    else if (v2_game_thread.joinable()) v2_game_thread.detach();
#else
    {
        std::lock_guard<std::mutex> lock(v2_barrier_mutex);
        v2_pending_phase = -2;
        v2_cv_start.notify_one();
    }
    if (v2_game_thread.joinable()) v2_game_thread.join();
#endif
}
