// probes_frame.cpp — the probes of the frame's begin, taken out of v2_phase_frame_begin: the hardware-watchpoint
// channel of the writer hunts, the phase map for scenario authoring, the serializer's roundtrip on the live DS and
// the two iron invariants of the shadow image. Each is env-gated but the invariants, which every frame checks; they
// listen at the points of the frame's begin (debug/watch.cpp, v2_watch_frame_begin).
// Below them, the probes taken out of the frame loop's other functions (engine/loop.cpp): the vsync wait's entry, a
// level transition's begin, the command queue at the post-VM phase, a blocking loop's tick, the viking switch
// loop's palette pass.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "debug/probes.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "headless/headless_dump.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_render_funcs.h"   // v2_m2c_base, v2_current_ds_val
#include "verify/watch.h"      // v2_verify_orig_frame: the original's frame of the post-VM records (0 in the game)

// The frame's begin at its entry.
void v2_probe_hw_wp_channel(void) {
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
}

// The frame's begin once the frame is counted (v2_dbg_pre_vm_iter is this frame's).
void v2_probe_phase_log(void) {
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
}

// The frame's begin before the sequencer's pump.
void v2_probe_gs_roundtrip(void) {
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
}

// The frame's begin after the sequencer's pump.
void v2_probe_gs_invariants(void) {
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
}

// sub_10130 (the vsync wait) at its entry.
void v2_probe_flip_wait(uint8_t* s) {
    // #32 localization probe: entry counter value = deterministic iteration
    // count of this wait (v2_render_callback DECs once per loop pass).
    if (getenv("V2_FLIPTRACE")) {
        static long _wn = 0;
        // v2_dbg_pre_vm_iter: engine/loop.h
        fprintf(stderr, "V2-WAIT[%ld] f=%d a39c=%04X\n",
                ++_wn, v2_dbg_pre_vm_iter, v2gs(s).vsync_count());
    }
}

// sub_10138's bit-1 path of the frame's head: a level transition begins.
void v2_probe_transition_entry(uint8_t* shadow, uint16_t buttons) {
    { static int _vt = 0;
      if (++_vt <= 10)
        fprintf(stderr, "V2-TRANS-ENTRY[%d]: pre=%d post=%d rec=%d buttons=%04X cur_lv=%04X next_lv=%04X\n",
            _vt, v2_dbg_pre_vm_iter, v2_dbg_post_vm_iter, v2_verify_orig_frame(), buttons,
            v2gs(shadow).level(), v2gs(shadow).level_load());
    }
}

// The post-VM phase at its entry, after the phase snapshot's compare.
void v2_probe_cmdq_post_vm(void) {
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
}

// A blocking loop's tick (v2_blocking_loop_tick), the frame counter bumped.
void v2_probe_loop_tick(const char* site) {
    { static int on = -1; if (on < 0) on = getenv("V2_DRAIN_LOG") ? 1 : 0;
      if (on) fprintf(stderr, "LOOPTICK f=%d %s\n", v2_dbg_pre_vm_iter, site); }   // the counter this tick produced
}

// The viking switch loop, before its call of sub_101be.
void v2_probe_101be_viking_switch(uint8_t* shadow) {
    // ROOT-CAUSE diag: tag this callsite (viking switch loop, mirror of eip 0x0174).
    { static int _vc = 0; _vc++;
      if (v2gs(shadow).pal_anim_en_b() != 0 && _vc <= 300) {
        fprintf(stderr, "V2-101BE-VSW[#%d] 2583=%02X cnt[0..7]=%02X %02X %02X %02X %02X %02X %02X %02X\n",
            _vc, v2gs(shadow).pal_anim_en_b(),
            v2gs(shadow).pal_anim_timer_bytes()[0], v2gs(shadow).pal_anim_timer_bytes()[1], v2gs(shadow).pal_anim_timer_bytes()[2], v2gs(shadow).pal_anim_timer_bytes()[3],
            v2gs(shadow).pal_anim_timer_bytes()[4], v2gs(shadow).pal_anim_timer_bytes()[5], v2gs(shadow).pal_anim_timer_bytes()[6], v2gs(shadow).pal_anim_timer_bytes()[7]);
      }
    }
}
