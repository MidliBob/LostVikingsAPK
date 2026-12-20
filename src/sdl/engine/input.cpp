// input.cpp — the input words: the read of sub_12352, the keyboard's mirror on the shadow DS, the demo input.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <atomic>
#include "engine/input.h"
#include "debug/probes.h"
#include "engine/fntest.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/watch.h"
#include "render.h"
#include "v2_coop.h"   // UX stage 8: per-player input words / active vikings (inert with one player)
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_input_recorder.h"
#include "v2_orig.h"
#include "v2_render_funcs.h"

uint16_t v2_input_snapshot = 0; // snapshot of input_keys taken by seg000 after orig sub_12352

// Phase 1: render thread directly writes word_30bbe (ds:0x86DE) — mirrors orig
// DOS INT 9 ISR semantics. Atomic update to:
//   - real DS (via m2c::m.word_30bbe in render.cpp)
//   - shadow DS at 0x86DE
//   - ALL stored phase snapshots at 0x86DE (test mode's listener of v2_watch_input_bit:
//     v2_patch_all_snaps_input, verify/psnap.cpp — see the "Variant D" comment near v2_psnap_ds)
//
// Implementation note: render thread writes are ISR-instant
// for game thread (sub_12352's `OR ax, word_30bbe` sees update immediately),
// while snapshot patching keeps verify infrastructure consistent.

// Render thread reads shadow word_288AC (intro mode flag) without locking —
// brief read of single uint16_t is atomic on x86. Used by render thread KEYDOWN
// handler to mirror orig INT9 ISR intro dispatch (eip 0x6458 CMP word_288AC, 0x8000).
uint16_t v2_shadow_word_288ac() {
    return v2gs(v2_vm_shadow_ds).game_mode_ac();
}

void v2_shadow_input_or(uint16_t bit) {
    if (!bit) return;
    __atomic_or_fetch(reinterpret_cast<uint16_t*>(&v2gs(v2_vm_shadow_ds).input_accum_lobref()),
                      bit, __ATOMIC_RELAXED);
    v2_watch_input_bit(bit, true);
}
void v2_shadow_input_and_not(uint16_t bit) {
    if (!bit) return;
    __atomic_and_fetch(reinterpret_cast<uint16_t*>(&v2gs(v2_vm_shadow_ds).input_accum_lobref()),
                      (uint16_t)~bit, __ATOMIC_RELAXED);
    v2_watch_input_bit(bit, false);
}

// Mirror orig sub_10350's spec_state OR-ins (seg000.cpp lines 2560-2563) to
// shadow synchronously in game thread, BEFORE orig's F10 detection runs. Needed
// so v2_pw_pre_loop (fired by sub_104a1's PW_ENTRY signal inside the same orig
// frame) reads correct shadow[0x91B0/A4/99/7C] state to pick F10 vs ESC path.
// v2_phase_post_flip3's PART A also does this OR but fires too LATE
// (after sub_104a1 → PW_ENTRY signal already happened).
void v2_spec_ors_mirror_10350() {
    // Read frame-frozen snapshot (sdl_spec_snap) — same value orig saw in
    // sub_10350. snap is now COPY semantics (sdl_spec_snapshot_take), so both
    // orig and v2 see identical frame-stable values — no race with render
    // thread KEYUP between reads. sdl_spec_state itself is SDL adapter state
    // (not real DS), so reading it satisfies "v2 from own shadow state" rule.
    v2gs(v2_vm_shadow_ds).key_f10_b(sdl_spec_get(DS_KEY_F10));
    V2_WRITE_91A4_SHAD(sdl_spec_get(DS_KEY_ALT), "v2:mirror_sub_10350");
    v2gs(v2_vm_shadow_ds).key_x_b(sdl_spec_get(DS_KEY_X));
    v2gs(v2_vm_shadow_ds).key_q_b(sdl_spec_get(DS_KEY_Q));
}

// Unified input read for inline sub_12352 sites. In V2_ONLY: reads live input_keys
// via v2_input_intro_mask (handles intro mode word_288ac=0x8000). In test mode:
// reads v2_input_snapshot atomic set by orig sub_12352 (synchronized with orig).
// Without this helper, V2_ONLY sites read v2_input_snapshot=0 → writes shadow[0x3BA]=0
// → next viking switch/dialog wait sees fake "newly pressed" → double-press bug.
uint16_t v2_input_or(uint8_t* shadow, uint16_t ax_prev) {
#ifdef V2_ONLY
    // V2_ONLY: render thread keeps shadow[0x86DE] (word_30bbe) updated correctly
    // for both intro mode (writes 0xFFFF) and normal mode (OR-bit). Read shadow
    // directly — no input_keys/input mask layer needed. Race-free atomic read.
    // (#81) no press_snap: tap delivery is new_kd-based in v2_read_input_12352_iter.
    uint16_t shadow_30bbe = *(volatile uint16_t*)(shadow + DS_INPUT_ACCUM);
    return ax_prev | shadow_30bbe;
#else
    return ax_prev | v2_input_snapshot;
#endif
}

// SDL replacement for orig int 9 ISR's effect on word_30bbe (ds:0x86DE).
// Original ISR (seg000_6440_proc):
//   - Normal mode (word_288ac != 0x8000): KEYDOWN OR's per-scancode input bit
//     into word_30bbe; KEYUP clears it. Game reads word_30bbe in sub_12352.
//   - Intro mode (word_288ac == 0x8000, eip 0x651F): non-spec key → MOV
//     word_30bbe = 0xFFFF (any-key edge signal). Movement keys do NOT leak
//     into game during intro.
// Our SDL handler doesn't have ISR; this helper applies the equivalent
// transformation to the OR'd `ax` value at the read point.
//
// Called from:
//   - seg000.cpp sub_12352 at eip 0x2363 (test mode orig executor)
//   - engine/loop.cpp v2_phase_pre_vm input read (V2_ONLY mode)
// Both reach the same read site at most once per frame, so the static
// `prev_intro_keys` evolves consistently within a single binary.
uint16_t v2_input_intro_mask(uint16_t prev_ax_or, uint16_t word_288ac, uint16_t input) {
    static uint16_t prev_intro_keys = 0;
    static bool     intro_signal_sticky = false;
    // (#81) press_snap removed: it OR'd a consumed press into the LEVEL word
    // for a whole extra frame. Taps are delivered by the draining sub_12352
    // call itself (new_kd OR at both call sites).
    if (word_288ac != 0x8000) {
        prev_intro_keys = 0;
        intro_signal_sticky = false;
        return prev_ax_or | input;
    }
    // INTRO MODE replication of orig INT9 ISR (eip 0x64CA dispatch + 0x651F
    // default). Orig: ANY keyboard event in intro sets word_30bbe = 0xFFFF
    // unconditionally, sticky until sub_11080 level reload clears it.
    // Brief tap (KEYDOWN+KEYUP entirely between intro_mask calls) handled
    // by render thread directly: when word_288AC == 0x8000, KEYDOWN writes
    // word_30bbe = 0xFFFF synchronously (atomic), matching orig INT9 sync
    // behavior exactly. See render.cpp KEYDOWN handler.
    if (input != prev_intro_keys) intro_signal_sticky = true;
    prev_intro_keys = input;
    if (intro_signal_sticky) return prev_ax_or | 0xFFFF;
    return prev_ax_or | input;
}
[[maybe_unused]] static uint16_t v2_word30BBE_snapshot = 0; // snapshot of word_30BBE at barrier sync point

// Task #37: mirror of the orig INT9 line eip 0x647F-0x6483 —
//   ax = ds:[si-0x7198] (si = scancode*2); word_2876C = ax.
// Fired from the SDL KEYDOWN handler for EVERY key press (typematic repeats
// included — DOS hardware repeat re-sent make codes, and the password
// bytecode polls/clears ds:0x028C per character). The LUT itself is the
// ORIGINAL static table read from DS (letters/digits → ASCII, ENTER/SPACE →
// 0x81, non-character keys → 0), never hardcoded here.
void v2_mirror_int9_char(uint8_t dos_scan) {
    uint16_t off = (uint16_t)((uint16_t)(dos_scan * 2) - 0x7198);
    {
        uint16_t val = *(uint16_t*)(v2_vm_shadow_ds + off);
        v2gs(v2_vm_shadow_ds).last_char(val);
    }
#ifndef V2_ONLY
    if (v2_m2c_base && v2_current_ds_val) {
        uint8_t* rds = v2_m2c_base + ((uint32_t)v2_current_ds_val << 4);
        v2gs(rds).last_char(*(uint16_t*)(rds + off));
    }
#endif
}

// sub_16528 (seg000): Save/set INT 9h keyboard handler. Verified with seg000 lines 13939-13956.
// INT(0x21, ax=0x3509); → get INT 9 vector → saves to cs:word_16436 (offset), cs:word_16438 (segment)
// INT(0x21, ax=0x2509, dx=0x6440); → set INT 9 to our handler at cs:0x6440
// DS writes: NONE — saves to CS segment temporaries.
// For v2: SDL handles keyboard input via SDL_GetKeyboardState.
[[maybe_unused]] static void v2_int9_install_16528(uint8_t* /*s*/) {
    // INT(0x21, ax=0x3509);  // DOS: get interrupt vector 9h (keyboard) → es:bx
    // cs:word_16436 = bx;    // save original handler offset
    // cs:word_16438 = es;    // save original handler segment
    // INT(0x21, ax=0x2509, ds=cs, dx=0x6440); // DOS: set INT 9 to our handler
}

// sub_12345 (eips 0x2345..0x2351): input state clear.
void v2_input_clear_12345(uint8_t* s) {
    v2gs(s).input_keys(0);   // word_28896
    v2gs(s).input_edges(0);  // word_28898
}

// Helper: replicate orig sub_12352 input read into shadow DS.
// orig sub_12352:
//   ax = 0
//   if [86DA] != 0: call sub_12ef8 (replay), ax = [86DC]
//   ax |= [86DE]                         // accumulated transitions
//   ax |= input_keys / v2_input_snapshot // SDL keyboard state
//   ds:[03B6] = ax                       // current input
//   ds:[03B8] = (ax ^ ds:[03BA]) & ax    // newly pressed (edge-trigger)
//   ds:[03BA] = ax                       // previous frame
void v2_read_input_12352_iter(uint8_t* shadow) {
    // SDL adapter compensation mirror — see seg000 sub_12352 (#81) comment:
    // single-delivery, no cross-frame latch. new_kd forces the prev word so
    // the edge fires in THIS call, and is OR'd into this call's ax below.
    uint16_t new_kd;
    {
#ifdef V2_ONLY
        // Seq channel: in V2_ONLY this mirror IS the world's only 12352 read —
        // count it and drain/inject recorder events here, before the exchange
        // (test mode does this in orig sub_12352; doing it in both would
        // double-count). Also fixes V2_ONLY recording, which previously had
        // no drain site at all (pending events flushed only at shutdown).
        v2_input_tick_12352();
        new_kd = sdl_input_press_edges.exchange(0, std::memory_order_relaxed);
        g_last_sub12352_new_keydowns = new_kd;
#else
        // test mode: orig sub_12352 drained press_edges and stashed the
        // value — shadow must force the SAME bits on its own prev copy.
        new_kd = g_last_sub12352_new_keydowns;
#endif
        if (new_kd) {
            v2gs(shadow).input_prev(v2gs(shadow).input_prev() & ((uint16_t)~new_kd));
        }
    }
#ifdef V2_ONLY
    // V2_ONLY: orig sub_12352 doesn't run → v2_input_snapshot stays 0.
    // Read SDL keyboard state directly via intro-mask helper (same as
    // v2_game_loop_pre_vm V2_ONLY branch). Without this, viking switch
    // wait loop never sees keypress → dialog stuck forever.
    //
    // NOTE: input_keys is held-state tracker (KEYDOWN ORs, KEYUP clears).
    // v2_load_level_11080 clears input_keys/input_keys_v2 in sync with shadow_30bbe
    // (orig sub_11080 eip 0x10E5 clears word_30bbe). Without that sync, a
    // held key across level transition would inject stale held state into
    // dialog cmd 4 wait → instant auto-dismiss. See v2_load_level_11080 (engine/level.cpp).
    uint16_t ax = 0;
    if (v2gs(shadow).joystick_present() != 0)
        ax = v2gs(shadow).input_joy();
    ax |= v2gs(shadow).input_accum();
    uint16_t w288ac = v2gs(shadow).game_mode_ac();
    ax = v2_input_intro_mask(ax, w288ac, input_keys);
    // (#81) tap delivery — same OR as the orig call site (normal mode only).
    if (w288ac != 0x8000) ax |= new_kd;
#else
    // Test mode: orig sub_12352 already folded the replay word (word_30bbc /
    // 0x86DC), word_30bbe (0x86DE) and intro_mask(input_keys) into its final ax
    // and latched it verbatim into v2_input_snapshot (seg000 eip 0x2367, the
    // instruction right before `MOV word_28896, ax`). So v2_input_snapshot IS
    // orig's word_28896 — use it directly.
    //
    // The previous code re-derived ax from shadow[0x86DA/DC/DE] and only THEN
    // OR'd v2_input_snapshot. That re-read word_30bbe (0x86DE), which the render
    // thread updates asynchronously on each SDL/replay KEYDOWN. A key edge (e.g.
    // 0x8000 Enter) landing between orig's latch and v2's read made v2's 0x03B6
    // carry a bit orig's didn't — an intermittent current_input divergence
    // (#83/#105 input-layer race; surfaced as a flaky intro.inp PSNAP fail at
    // PRE_VM_END). word_30bbe is already inside v2_input_snapshot, so the re-read
    // was both redundant and racy.
    uint16_t ax = v2_input_snapshot;
#endif
    v2gs(shadow).input_keys(ax);
    uint16_t prev = v2gs(shadow).input_prev();
    v2gs(shadow).input_edges((ax ^ prev) & ax);
    v2gs(shadow).input_prev(ax);
#ifdef V2_ONLY
    v2_coop_read_inputs(shadow);        // UX stage 8: the words of players 2..3 for this read
    // V2_INPUT_LOG=1: every read of this mirror — the game frame, the words it
    // produced (held / edges / the previous word), what fed them (the tap
    // accumulator, the render thread's held word, the ISR word 0x86DE) and the
    // active viking's world position at the read (the previous tick's result)
    { static int lg = -1; if (lg < 0) { const char* e = getenv("V2_INPUT_LOG"); lg = (e && *e == '1') ? 1 : 0; }
      if (lg) { const uint16_t vk = v2gs(shadow).active_viking();
          fprintf(stderr, "INPUT f%d keys=%04X edges=%04X prev=%04X | new_kd=%04X held=%04X accum=%04X | vik %02X at %d,%d\n",
                  v2_dbg_pre_vm_iter, ax, (uint16_t)((ax ^ prev) & ax), prev, new_kd, input_keys, v2gs(shadow).input_accum(),
                  vk, *(int16_t*)(shadow + vk + OBJ_WORLD_X), *(int16_t*)(shadow + vk + OBJ_WORLD_Y)); } }
#endif
}

// sub_12d72: demo input record/replay tick. ds:0x3CC = mode. Positive →
// no-op. 0x8000/0x8002 → replay: ESC bit ([3B6]&0x1000) poisons [3CE]/[3D0]
// to 0xFFFF; while [3CE]!=0: DEC + OR [86DE]|=[3D0]; else pop a (keys,count)
// pair from the [2191]-queue ([86DE]=[3D0]=keys, [3CE]=count-1, head+=4).
// Other negative → record: [3CE]==0 seeds [3D0]=[3B6],[3CE]=1; same keys →
// [3CE]++; changed → flush: BOTH stores hit [bx+0x2191] (orig does NOT
// reload bx after the head+=2 — the counter overwrites the keys word; exact
// original behavior, replicated bit-for-bit), head+=4, reseed.
void v2_demo_input_12d72(uint8_t* s) {
    int16_t ax = (int16_t)v2gs(s).game_mode_ac();
    if (ax >= 0) {
        // locret_12dc3: no transition active
    } else if (ax == (int16_t)0x8000 || ax == (int16_t)0x8002) {
        // loc_12dd2: replay path
        if (v2gs(s).input_keys() & 0x1000) {
            v2gs(s).scratch_3ce(0xFFFF);
            v2gs(s).scratch_3d0(0xFFFF);
        }
        if (v2gs(s).scratch_3ce() != 0) {
            v2gs(s).scratch_3ce((uint16_t)(v2gs(s).scratch_3ce() - 1));
            v2gs(s).input_accum(v2gs(s).input_accum() | v2gs(s).scratch_3d0());
        } else {
            // loc_12dfa: pop (keys,count) pair from the ds:0x2191 queue
            uint16_t bx = v2gs(s).obj_queue_head();
            v2gs(s).input_accum(*(uint16_t*)(s + (uint16_t)(bx + DS_OBJ_QUEUE_HEAD)));
            v2gs(s).scratch_3d0(*(uint16_t*)(s + (uint16_t)(bx + DS_OBJ_QUEUE_HEAD)));
            uint16_t cnt = *(uint16_t*)(s + (uint16_t)(bx + DS_TRANSITION_CHUNK_BUF));
            v2gs(s).scratch_3ce(cnt - 1);
            v2gs(s).obj_queue_head(bx + 4);
        }
    } else {
        // record path
        if (v2gs(s).scratch_3ce() == 0) {
            // loc_12dc4: seed tracking
            v2gs(s).scratch_3d0(v2gs(s).input_keys());
            v2gs(s).scratch_3ce(1);
        } else {
            uint16_t cur = v2gs(s).input_keys();
            uint16_t prev = v2gs(s).scratch_3d0();
            if (cur == prev) {
                v2gs(s).scratch_3ce((uint16_t)(v2gs(s).scratch_3ce() + 1));
            } else {
                // loc_12d9b: flush — bx loaded ONCE; the head+=2 changes the
                // MEMORY word, not bx, so both stores land on bx+0x2191 and
                // the counter overwrites the keys word (original artifact).
                uint16_t bx = v2gs(s).obj_queue_head();
                *(uint16_t*)(s + (uint16_t)(bx + DS_OBJ_QUEUE_HEAD)) = prev;
                v2gs(s).obj_queue_head_ref() += 2;
                *(uint16_t*)(s + (uint16_t)(bx + DS_OBJ_QUEUE_HEAD)) = v2gs(s).scratch_3ce();
                v2gs(s).obj_queue_head_ref() += 2;
                v2gs(s).scratch_3d0(cur);
                v2gs(s).scratch_3ce(1);
            }
        }
    }
}

// The function tests' wrappers over this file's replicas (engine/fntest.h): compiled in test mode only.
#ifndef V2_ONLY
#include "engine/fntest/input.inc"
#endif
