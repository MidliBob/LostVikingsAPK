// probes_vik.cpp — V2_VIK_DBG: the forensics of the viking slots (the scene trio that disappeared after the vortex,
// the walk-in choreography of UX stage 1), taken out of the functions they stood in: the slots' line of the frame's
// head, the spawn calls with their outcome, the game mode init. Env-gated, silent otherwise.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "debug/probes.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_obj_view.h"

// sub_11446: the game mode byte is read.
void v2_probe_vik_mode_init(uint8_t* s, uint16_t mode) {
    { // V2_VIK_DBG forensics (scene trio)
        static int vd = -1;
        if (vd < 0) { const char* e = getenv("V2_VIK_DBG"); vd = (e && *e=='1') ? 1 : 0; }
        if (vd) {
            // v2_dbg_pre_vm_iter: engine/loop.h
            fprintf(stderr, "VIKDBG f%d MODE-INIT level=%d mode=%02X spawn=(%d,%d) code=%04X anim=%04X pool0=%04X\n",
                    v2_dbg_pre_vm_iter, v2gs(s).level(), mode,
                    (int16_t)v2gs(s).spawn_x(), (int16_t)v2gs(s).spawn_y(),
                    v2gs(s).spawn_code(), v2gs(s).spawn_anim(), v2gs(s).spawn_pool0());
        }
    }
}

// sub_13809 (the spawn of an object): V2_VIK_DBG=1: scene-spawn forensics (viking trio disappearing after the
// vortex, user report) — log every spawn call with its args and outcome. One flag for the five outcomes.
static bool vik_spawn_dbg(void) {
    static int vik_dbg = -1;
    if (vik_dbg < 0) { const char* e = getenv("V2_VIK_DBG"); vik_dbg = (e && *e=='1') ? 1 : 0; }
    return vik_dbg != 0;
}
// the gate of sub_13d30 denied the spawn, or the object table is full
void v2_probe_vik_spawn_denied(uint8_t* s, uint16_t code_seg_idx, uint16_t di_spawn, uint16_t si_anim, const char* outcome) {
    if (vik_spawn_dbg()) fprintf(stderr, "VIKDBG f%d SPAWN code=%04X di=%04X anim=%04X x=%d y=%d -> %s\n",
                             v2_dbg_pre_vm_iter, code_seg_idx, di_spawn, si_anim,
                             (int16_t)v2gs(s).text_col(), (int16_t)v2gs(s).text_row(), outcome);
}
// a slot is found
void v2_probe_vik_spawn_slot(uint8_t* s, uint16_t code_seg_idx, uint16_t di_spawn, uint16_t si_anim, uint16_t slot) {
    if (vik_spawn_dbg()) fprintf(stderr, "VIKDBG f%d SPAWN code=%04X di=%04X anim=%04X x=%d y=%d -> slot=%04X\n",
                         v2_dbg_pre_vm_iter, code_seg_idx, di_spawn, si_anim,
                         (int16_t)v2gs(s).text_col(), (int16_t)v2gs(s).text_row(), (uint16_t)slot);
}
// the template init or the sub-sprite allocation failed: the slot is freed
void v2_probe_vik_spawn_failed(uint16_t code_seg_idx, const char* outcome) {
    if (vik_spawn_dbg()) fprintf(stderr, "VIKDBG f%d SPAWN code=%04X -> %s\n",
                             v2_dbg_pre_vm_iter, code_seg_idx, outcome);
}

// The frame's head (v2_game_loop_pre_vm), after the demo input tick.
void v2_probe_vik_slots(uint8_t* shadow) {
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
}
