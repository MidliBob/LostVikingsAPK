// watch.cpp — who listens to the engine's watch points (engine/watch.h) in every build, the game too: the mirror's
// own invariants and post-conditions. Test mode's compares with the original listen in verify/watch.cpp.
#include <cstdint>
#include <cstdio>
#include "engine/watch.h"
#include "presenter.h"   // input_keys_v2
#include "render.h"      // input_keys
#include "verify/coverage.h"
#include "verify/ds_verify.h"
#include "verify/psnap.h"
#include "verify/sfx_audit.h"
#include "verify/watch.h"

// The mirror's own invariants: object bounds, the page roles, object references.
static void v2_watch_invariants(uint8_t* shadow) {
    v2_vm_verify_object_consistency(shadow);
    v2_vm_verify_page_state(shadow);
    v2_vm_verify_object_refs(shadow);
}

// The end of the init path's full frame (v2_run_animation_vm).
void v2_watch_init_frame_end(uint8_t* shadow) { v2_watch_invariants(shadow); }

// The end of a frame (v2_phase_frame_end, its work done).
void v2_watch_frame_end(uint8_t* shadow) { v2_watch_invariants(shadow); }

// The level is loaded (the end of v2_load_level_11080, the mirror of sub_11080).
void v2_watch_level_loaded(uint8_t* s) {
    // B3: post-condition verify on input-layer state after v2_load_level_11080.
    // Two classes of fields:
    //   (a) Explicitly cleared by orig sub_11080 (verified seg000:3740-3741+10E5):
    //       0x86DE word_30bbe, 0x03B6 word_28896, 0x03B8 word_28898 → MUST = 0
    //   (b) NOT cleared by orig — orig leaves stale, overwritten by next sub_12352:
    //       0x03BA word_2889a → orig value is whatever sub_12352 last computed
    //       Compare v2 shadow vs real_ds for symmetry, NOT against expected=0.
    //   (c) m2c-port-specific SDL adapter held trackers:
    //       input_keys, input_keys_v2 → must be 0 (v2_load_level_11080 explicit sync)
    {
        struct { uint16_t off; const char* name; } cleared[] = {
            {0x86DE, "shadow_30bbe"},
            {0x03B6, "current_input"},
            {0x03B8, "edge_input"},
        };
        for (auto& c : cleared) {
            uint16_t v = *(uint16_t*)(s + c.off);
            if (v != 0) {
                static bool _logged[3] = {0};
                int idx = (&c - cleared);
                if (!_logged[idx]) {
                    _logged[idx] = true;
                    fprintf(stderr, "V2-INPUT-POST-11080: shadow[0x%04X] (%s) = 0x%04X (expected 0, orig clears here)\n",
                        c.off, c.name, v);
                }
            }
        }
#ifndef V2_ONLY
        v2_verify_level_loaded_input(s);   // test mode's part (b): verify/watch.cpp
#endif
        uint16_t ik = __atomic_load_n(&input_keys, __ATOMIC_RELAXED);
        uint16_t ikv = __atomic_load_n(&input_keys_v2, __ATOMIC_RELAXED);
        if (ik != 0 || ikv != 0) {
            static bool _logged_ik = false;
            if (!_logged_ik) {
                _logged_ik = true;
                fprintf(stderr, "V2-INPUT-POST-11080: input_keys=0x%04X input_keys_v2=0x%04X (expected 0,0 — v2 SDL adapter sync)\n",
                    ik, ikv);
            }
        }
    }
}

// The run's final reports — before an _exit that passes the atexit handlers by. Test mode: the SFX audit, then the
// opcode coverage, then the phase snapshots' summary with the judge's counts; the game: the opcode coverage (it has
// no original to audit against or to compare with).
void v2_watch_final_reports(void) {
#ifndef V2_ONLY
    v2_audit_dump_final();
#endif
    v2_dump_opcode_coverage();
#ifndef V2_ONLY
    v2_dump_psnap_summary();
#endif
}
