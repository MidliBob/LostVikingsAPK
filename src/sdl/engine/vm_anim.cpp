// vm_anim.cpp — the animation command interpreter (sub_13084 and the handlers of off_30BC6).
#include <cstdint>
#include <cstdio>
#ifndef _WIN32
#include <unistd.h>    // _exit, close, syscall — some libcs pull these in transitively, Ubuntu's does not.
#endif
#include <SDL2/SDL.h>
#include "debug/probes.h"
#include "engine/fntest.h"
#include "engine/level.h"
#include "engine/memory.h"
#include "engine/sound.h"
#include "engine/vm_core.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "engine/vm_ops.h"
#include "render.h"
#include "v2_ds_layout.h"
#include "v2_fn_test.h"
#include "v2_gamestate.h"
#include "v2_obj_view.h"
#include "v2_render_funcs.h"
#include "v2_snes_sound.h"   // UX stage 10: the SNES DE sound option (hooks below)
#include "verify/coverage.h"

// Units 152-153: sub_13084 (anim command interpreter core) / sub_135cf
// (anim velocity tail).
static void v2_vm_run_anim_frame(V2VM& vm, uint16_t& anim_bx);
uint16_t v2_fntest_call_sub_13084(uint8_t* test_shadow, uint16_t bx, uint16_t obj) {
    v2_vm_init_table();
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    int saved_soft = v2_fntest_vm_soft;
    v2_fntest_vm_soft = 1;
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    vm.es = test_shadow;            // oracle runs with es == ds (script in DS image)
    vm.obj = obj;
    uint16_t anim_bx = bx;
    v2_vm_run_anim_frame(vm, anim_bx);
    v2_replay_verify_active = saved_rv;
    v2_fntest_vm_soft = saved_soft;
    v2_vm_acc_base = saved_acc;
    return anim_bx;
}
void v2_fntest_call_sub_135cf(uint8_t* test_shadow, uint16_t di) {
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    vm.obj = di;
    v2_vm_anim_tail_135cf(vm);
}
// Anim frame interpreter units: sub_1303a (cmd loop core) / sub_13031
// (+ sub_135cf tail). The anim script lives INSIDE the DS image (the
// oracle enters with es==ds), so vm.es = the case image too.
void v2_fntest_call_anim(uint8_t* test_shadow, uint16_t obj, int which) {
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    vm.es = test_shadow;
    // anim cmds read constant tables from the CS segment (e.g. cmd 0x15's
    // sprite-type table at cs:0x32D7) — point at real seg000 like the game.
    vm.cs_base = v2_m2c_base ? v2_m2c_base + 0x1A20 : nullptr;
    vm.obj = obj; vm.pc = 0; vm.running = true; vm.carry = false;
    vm.slot = obj / 2;
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;
    v2_fntest_vm_soft = 1;
    v2_vm_anim_interp_1303a(vm);
    if (which) v2_vm_anim_tail_135cf(vm);
    v2_replay_verify_active = saved_rv;
    v2_vm_acc_base = saved_acc;
}

// Animation frame bytecode interpreter — replicates sub_13084.
// Reads animation commands from es:anim_bx via off_30BC6 dispatch (ds:0x86E6).
// Timer at ds:0x78 delays between frames.
// Debug ring buffer for anim cmd trace (last N commands before error):
// struct AnimCmdTrace is defined in engine/vm_gen.h (the anim executors fill it).
AnimCmdTrace v2_anim_trace[16];   // extern in engine/vm_gen.h
int v2_anim_trace_idx = 0;
static void v2_vm_run_anim_frame(V2VM& vm, uint16_t& anim_bx) {
    uint16_t timer = vm.ds_read(DS_ANIM_TIMER);
    if (timer > 0) {
        vm.ds_write(DS_ANIM_TIMER, timer - 1);
        if (timer - 1 > 0) return;
    }
    int max = 200;
#ifdef V2_GENCODE
    // Stage 3A anim: transpiled cmd dispatch; unknown bx falls back to
    // the interpreter loop below (shared max budget).
    if (v2_gen_anim_dispatch(vm, anim_bx, max)) return;
    // #96: unknown anim bx — the generated model is total on live data;
    // the loop below survives only for the fn-test units (and, #112 tail,
    // for a modded template chunk the gen constants no longer describe).
    if (v2_gencode_enabled() && !v2_fntest_loop_allowed && !v2_gen_tmpl_dirty) {
        fprintf(stderr, "FATAL: #96 anim bx 0x%04X outside the generated model "
                "(obj=%d) — interpreter loop is retired\n", anim_bx, vm.obj);
        need_quit = true; SDL_Delay(50); _exit(1);
    }
#endif
    while (max-- > 0) {
        v2_interp_fallback_note(1, anim_bx);   // #96 probe: anim cmds by the loop
        v2_v2_anim_cmd_count++;
        uint16_t bx_before = anim_bx;
        uint8_t cmd = vm.es[anim_bx++];
        if (cmd <= 0x1A) v2_op_anim_count[cmd]++;  // B5 coverage
        uint16_t handler = v2gs(vm.shadow).cmd_handler_tbl(cmd);
        // Debug: catch invalid anim commands
        if (cmd > 0x1A) {
            static bool dbg = false;
            if (!dbg) {
                dbg = true;
                uint16_t di = vm.global_r(DS_CUR_OBJ);
                printf("V2-VM: BAD anim cmd 0x%02X (cs:0x%04X) at bx=0x%04X obj=%d di=%d\n",
                       cmd, handler, bx_before, vm.obj, di);
                printf("  es=%p cs_base=%p es-cs_base=0x%lX\n",
                       (void*)vm.es, (void*)vm.cs_base,
                       vm.es ? (long)(vm.es - vm.cs_base) : -1);
                printf("  ds:[di+OBJ_ANIM_PC]=0x%04X ds:[di+OBJ_CODE_SEG]=0x%04X ds:0x78=0x%04X ds:[di+OBJ_ANIM_TIMER]=0x%04X\n",
                       ObjRef{vm, di}.u16(OBJ_ANIM_PC), ObjRef{vm, di}.u16(OBJ_CODE_SEG),
                       vm.ds_read(DS_ANIM_TIMER), ObjRef{vm, di}.u16(OBJ_ANIM_TIMER));
                printf("  bytes at es:bx-2..bx+4: %02X %02X [%02X] %02X %02X %02X %02X\n",
                       vm.es[bx_before-2], vm.es[bx_before-1],
                       vm.es[bx_before], vm.es[bx_before+1],
                       vm.es[bx_before+2], vm.es[bx_before+3], vm.es[bx_before+4]);
                printf("V2-VM: last anim cmds before error:\n");
                for (int i = 0; i < 16; i++) {
                    int j = (v2_anim_trace_idx + i) & 15;
                    AnimCmdTrace& t = v2_anim_trace[j];
                    if (t.handler == 0 && t.cmd == 0) continue;
                    printf("  cmd=0x%02X handler=0x%04X bx: 0x%04X -> 0x%04X (consumed %d)\n",
                           t.cmd, t.handler, t.bx_before, t.bx_after,
                           (int)t.bx_after - (int)t.bx_before);
                }
            }
        }

        uint16_t _anim_bx_before = anim_bx;
        bool _ok = v2_vm_exec_anim_cmd(vm, handler, anim_bx, cmd);
        // Stage-1 anim-VM ground truth (V2_ANIM_DUMP): shared helper —
        // the gencode anim executors record the same stream.
        v2_animdump_note(vm.shadow, _anim_bx_before, cmd, anim_bx);

        if (!_ok) {
            // Record trace entry
            AnimCmdTrace& t = v2_anim_trace[v2_anim_trace_idx & 15];
            t.cmd = cmd; t.handler = handler; t.bx_before = bx_before; t.bx_after = anim_bx;
            v2_anim_trace_idx++;
            return;
        }

        // Record trace entry
        AnimCmdTrace& t = v2_anim_trace[v2_anim_trace_idx & 15];
        t.cmd = cmd; t.handler = handler; t.bx_before = bx_before; t.bx_after = anim_bx;
        v2_anim_trace_idx++;
    }
}

// Execute a single anim cmd. Returns true = continue (next cmd), false = exit (end/delay).
bool v2_vm_exec_anim_cmd(V2VM& vm, uint16_t handler, uint16_t& anim_bx, uint8_t cmd) {
    switch (handler) {
        case 0x34D3: // [3] sub_134d3: JUMP — bx = es:[bx]
            anim_bx = *(uint16_t*)(vm.es + anim_bx);
            return true;

        case 0x34CA: // [5] sub_134ca: LOOP START — save bx+2, jump
            vm.ds_write(DS_ANIM_CONT, anim_bx + 2);
            anim_bx = *(uint16_t*)(vm.es + anim_bx);
            return true;

        case 0x34D7: // [6] sub_134d7: LOOP BACK — bx = ds:0x7A
            anim_bx = vm.ds_read(DS_ANIM_CONT);
            return true;

        case 0x3674: // [4] sub_13674: SKIP 1 BYTE
            anim_bx += 1;
            return true;

        case 0x77B2: { // [2] sub_177b2: PLAY SOUND — 2 bytes
            // Original sub_177b2 (eip 0x77B2):
            //   MOV ax, es:[bx]   ; read uint16 (2 bytes from anim data)
            //   ADD bx, 2
            //   AND ax, 0FFh      ; take low byte = sequence number
            //   fall-through to sub_177bb → play SFX
            // Task #85: this was a stub — orig fires SFX from animation (e.g., dinosaur
            // bite seq=0x50, mouth seq=0x26). Without this, v2 silently drops anim sounds.
            uint16_t ax_word = *(uint16_t*)(vm.es + anim_bx);
            anim_bx += 2;
            uint16_t seq = ax_word & 0xFF;
            if (vm.ds_read(DS_SFX_MUTE) == 0) {  // mute check (mirror sub_177bb)
                v2_snes_sfx_vol_hint = ax_word >> 8;     // UX stage 10: the console's volume byte ($D6CF path)
                fx::play_sfx(vm.shadow, seq, vm.global_r(DS_CUR_OBJ));
                v2_snes_sfx_vol_hint = -1;
            }
            return true;
        }

        case 0x31A4: { // [8] sub_131a4: Set sub-sprite X absolute — 2 bytes PER sub-sprite (LOOPS!)
            // Orig sub_131a4 (eip 0x31A4, body at loc_131B5..loc_131DA): do-while pattern.
            // Body executes UNCONDITIONALLY once, then `add si, 2; cmp si, ds:80h; jl loop`.
            // If ds:0x7C == ds:0x80 (zero range), orig still runs body once with garbage data,
            // exits with si = ds:0x7C + 2. v2 must match exactly — off-by-2 in residual writes.
            uint16_t si = vm.ds_read(DS_ANIM_SLOT);
            uint16_t di = vm.global_r(DS_CUR_OBJ);
            ObjRef self{vm, di};
            uint16_t dx_base = self.u16(OBJ_WORLD_X);
            uint16_t end_si = vm.ds_read(DS_ANIM_SLOT_END);
            do {
                ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                int16_t off = *(int16_t*)(vm.es + anim_bx); anim_bx += 2;
                uint16_t x = (uint16_t)(dx_base + off);
                sub.w16(OBJ_SPRITE_X, x);
                if (!(sub.u16(OBJ_SPRITE_FLAGS) & 0x1000)) {
                    sub.w16(OBJ_SPRITE_CUR_X, x);
                    sub.w16(OBJ_SPRITE_OLD_X, x);
                    sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) | 0x1000);
                }
                sub.w16(OBJ_DIRTY_MODE, 0x202);
                si += 2;
            } while ((int16_t)si < (int16_t)end_si);
            // After loop: hflip check → JMP loc_136FC if flag 0x40 set
            di = vm.global_r(DS_CUR_OBJ);
            ObjRef hobj{vm, di};
            if (hobj.flags() & 0x40) {
                // loc_136FC: flip X for all sub-sprites using [1A85,1AAD) range.
                // Orig loop loc_13711 is a DO-WHILE (body, then ADD/CMP/JL) —
                // at least one iteration when [di+1AD5h] != 0.
                if (hobj.u16(OBJ_SUB_COUNT) != 0) {
                    uint16_t dx2 = hobj.u16(OBJ_WORLD_X) * 2; // parent X * 2
                    uint16_t cx_end = hobj.u16(OBJ_SUB_END);
                    uint16_t d = hobj.u16(OBJ_SUB_SLOT);
                    do {
                        ObjRef sd{vm, d};   // #38: sub-sprite view (cursor d)
                        uint16_t ax_flip = dx2 - sd.u16(OBJ_SPRITE_X) - sd.u16(OBJ_STRIP_COUNT);
                        sd.w16(OBJ_SPRITE_X, ax_flip);
                        sd.w16(OBJ_SPRITE_FLAGS, sd.u16(OBJ_SPRITE_FLAGS) | 0x200); // OR, not XOR!
                        sd.w16(OBJ_DIRTY_MODE, 0x202);
                        d += 2;
                    } while ((int16_t)d < (int16_t)cx_end);
                }
            }
            return true;
        }

        case 0x323D: { // [10] sub_1323d: Set sub-sprite Y absolute — 2 bytes PER sub-sprite (LOOPS!)
            // Orig sub_1323d (eip 0x323D, body at loc_13249..loc_1326b): do-while pattern.
            // Body executes UNCONDITIONALLY once, then `add si, 2; cmp si, ds:80h; jl loop`.
            // If ds:0x7C == ds:0x80 (zero range), orig still runs body once with garbage data,
            // exits with si = ds:0x7C + 2. The previous v2 used `for (...)` which skips body
            // entirely on zero range — caused off-by-2 residual at sub-sprite Y (0x77D-0x789).
            uint16_t si = vm.ds_read(DS_ANIM_SLOT);
            uint16_t di = vm.global_r(DS_CUR_OBJ);
            ObjRef self{vm, di};
            uint16_t dx_base = self.u16(OBJ_WORLD_Y);
            uint16_t end_si = vm.ds_read(DS_ANIM_SLOT_END);
            do {
                ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                int16_t off = *(int16_t*)(vm.es + anim_bx); anim_bx += 2;
                uint16_t y = (uint16_t)(dx_base + off);
                sub.w16(OBJ_SPRITE_Y, y);
                if (!(sub.u16(OBJ_SPRITE_FLAGS) & 0x800)) {
                    sub.w16(OBJ_SPRITE_CUR_Y, y);
                    sub.w16(OBJ_SPRITE_OLD_Y, y);
                    sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) | 0x800);
                }
                sub.w16(OBJ_DIRTY_MODE, 0x202);
                si += 2;
            } while ((int16_t)si < (int16_t)end_si);
            // After loop: vflip check using si (loop exit value, NOT ds:42h!)
            // Original: TEST [si+1585h], 80h; JZ ret; JMP loc_137B8
            // si at this point = end_si (post-loop). loc_137B8 uses si as object.
            ObjRef vobj{vm, si};   // #38: si is now the post-loop OBJECT, not the cursor
            if (vobj.flags() & 0x80) {
                // loc_137B8: flip Y for all sub-sprites. Orig loop loc_137CE
                // is a DO-WHILE — at least one iteration when [si+1AD5h] != 0.
                if (vobj.u16(OBJ_SUB_COUNT) != 0) {
                    uint16_t dx2 = vobj.u16(OBJ_WORLD_Y) * 2;
                    uint16_t cx_end = vobj.u16(OBJ_SUB_END);
                    uint16_t d = vobj.u16(OBJ_SUB_SLOT);
                    do {
                        ObjRef sd{vm, d};   // #38: sub-sprite view (cursor d)
                        uint16_t ay = dx2 - sd.u16(OBJ_SPRITE_Y) - sd.u16(OBJ_STRIP_COUNT);
                        sd.w16(OBJ_SPRITE_Y, ay);
                        sd.w16(OBJ_SPRITE_FLAGS, sd.u16(OBJ_SPRITE_FLAGS) | 0x400);
                        sd.w16(OBJ_DIRTY_MODE, 0x202);
                        d += 2;
                    } while ((int16_t)d < (int16_t)cx_end);
                }
            }
            return true;
        }

        case 0x3158: { // [7] sub_13158: X signed offset — 1 byte.
            // Masked: loop sub-sprites, ADD offset to each [si+64D].
            // Unmasked: ADD (offset & 0xFF) << 8 to OBJECT X velocity [di+1945].
            // Orig sub_13158 (loc_1317a): do-while pattern. Body executes once unconditionally
            // before `add si, 2; cmp si, ds:80h; jl loop`. v2 must match — off-by-2 bug otherwise.
            uint16_t si = vm.ds_read(DS_ANIM_SLOT);
            int8_t raw = (int8_t)vm.es[anim_bx++];
            int16_t off = raw;
            uint16_t di = vm.global_r(DS_CUR_OBJ);
            ObjRef self{vm, di};
            if (self.flags() & 0x40) off = -off;
            uint16_t end_s = vm.ds_read(DS_ANIM_SLOT_END);
            if (vm.ds_read(DS_ANIM_SUB_MASK) != 0) {
                uint16_t dx = vm.ds_read(DS_ANIM_SUB_MASK);
                do {
                    ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                    if (sub.u16(OBJ_SUB_CLASS) & dx) {   // 0x54D: sub-sprite class mask (unnamed)
                        sub.w16(OBJ_SPRITE_X, sub.u16(OBJ_SPRITE_X) + (uint16_t)off);
                        sub.w16(OBJ_DIRTY_MODE, 0x202);
                    }
                    si += 2;
                } while ((int16_t)si < (int16_t)end_s);
            } else {
                uint16_t vel_add = ((uint16_t)(off & 0xFF)) << 8;
                self.w16(OBJ_VEL_X, self.u16(OBJ_VEL_X) + vel_add);
                ObjRef{vm, si}.w16(OBJ_DIRTY_MODE, 0x202);
            }
            return true;
        }

        case 0x31F1: { // [9] sub_131f1: Y signed offset — 1 byte.
            // Masked: loop sub-sprites, ADD signed offset to each [si+74D].
            // Unmasked: ADD (offset & 0xFF) << 8 to OBJECT Y velocity [di+196D].
            // Orig sub_131f1 (loc_13213): do-while pattern. Body executes once unconditionally.
            uint16_t si = vm.ds_read(DS_ANIM_SLOT);
            int8_t raw = (int8_t)vm.es[anim_bx++]; // CBW
            int16_t off = raw; // sign-extend to 16-bit
            uint16_t di = vm.global_r(DS_CUR_OBJ);
            ObjRef self{vm, di};
            if (self.flags() & 0x80) off = -off; // vflip
            uint16_t end_s = vm.ds_read(DS_ANIM_SLOT_END);
            if (vm.ds_read(DS_ANIM_SUB_MASK) != 0) {
                // Masked: loop, ADD offset to matching sub-sprites' Y position
                uint16_t dx = vm.ds_read(DS_ANIM_SUB_MASK);
                do {
                    ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                    if (sub.u16(OBJ_SUB_CLASS) & dx) {   // 0x54D: sub-sprite class mask (unnamed)
                        sub.w16(OBJ_SPRITE_Y, sub.u16(OBJ_SPRITE_Y) + (uint16_t)off);
                        sub.w16(OBJ_DIRTY_MODE, 0x202);
                    }
                    si += 2;
                } while ((int16_t)si < (int16_t)end_s);
            } else {
                // Unmasked: add (off & 0xFF) << 8 to object Y velocity
                uint16_t vel_add = ((uint16_t)(off & 0xFF)) << 8;
                self.w16(OBJ_VEL_Y, self.u16(OBJ_VEL_Y) + vel_add);
                ObjRef{vm, si}.w16(OBJ_DIRTY_MODE, 0x202);
            }
            return true;
        }

        case 0x345E: { // [13] loc_1345e: Set mask — 1 byte → ds:0x38C
            uint8_t mask = vm.es[anim_bx++];
            vm.ds_write(DS_ANIM_SUB_MASK, mask);
            return true;
        }

        case 0x3474: { // [15] loc_13474: Set delay timer — 1 byte → ds:0x78 (WORD write, ah=0), EXIT
            // Orig: MOV ax, es:[bx]; INC bx; AND ax, 0xFF; MOV word ptr ds:78h, ax
            // → ds:0x78 = byte_value (low), ds:0x79 = 0 (high). Comment said BYTE — was WRONG.
            uint8_t delay = vm.es[anim_bx++];
            vm.ds_write(DS_ANIM_TIMER, (uint16_t)delay);  // WORD write: ah=0
            return false;
        }

        case 0x346D: // [14] loc_1346d: END FRAME — POP + RETN
            return false;

        case 0x3286: // [11] loc_13286: INT 3 (debug) — nop
            return true;

        case 0x30A2: { // [0] sub_130a2: Advance sprite data offset. 1 byte.
            // byte * 72 = byte*8 + byte*64 added to sub-sprite ds:[si+0x84D].
            // BOTH slot loops are DO-WHILE in orig (loc_130C1/loc_130DB:
            // body first, ADD si,2 / CMP si,[80h] / JL) — at least one
            // iteration even when [7Ch] >= [80h].
            uint8_t frm = vm.es[anim_bx++];
            uint16_t offset = (uint16_t)(frm * 72);
            uint16_t mask_val = vm.ds_read(DS_ANIM_SUB_MASK);
            uint16_t si = vm.ds_read(DS_ANIM_SLOT);
            uint16_t end = vm.ds_read(DS_ANIM_SLOT_END);
            if (mask_val != 0) {
                do {                                          // loc_130C1
                    ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                    if (sub.u16(OBJ_SUB_CLASS) & mask_val) {   // 0x54D: sub-sprite class mask (unnamed)
                        sub.w16(OBJ_SPRITE_OFF, sub.u16(OBJ_SPRITE_OFF) + offset);
                        sub.w16(OBJ_DIRTY_MODE, 0x202);
                    }
                    si += 2;
                } while ((int16_t)si < (int16_t)end);
            } else {
                do {                                          // loc_130DB
                    ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                    sub.w16(OBJ_SPRITE_OFF, sub.u16(OBJ_SPRITE_OFF) + offset);
                    sub.w16(OBJ_DIRTY_MODE, 0x202);
                    si += 2;
                } while ((int16_t)si < (int16_t)end);
            }
            return true;
        }

        case 0x30EF: { // [1] sub_130ef: Advance sprite with conditional mask. 1 byte.
            // Same as 0x30A2 but different mask source: uses ds:[obj+0x1855] as cx
            // and checks ds:0x38C for mask filtering
            // BOTH slot loops are DO-WHILE in orig (loc_13106/loc_13132) —
            // at least one iteration even when [7Ch] >= [80h]; byte
            // consumption follows (one byte is read for the first slot
            // unconditionally on the unmasked path).
            uint16_t si = vm.ds_read(DS_ANIM_SLOT);
            uint16_t di = vm.global_r(DS_CUR_OBJ);
            ObjRef selfb{vm, di};
            uint16_t cx = selfb.u16(OBJ_SPRITE_BASE);
            uint16_t mask_val = vm.ds_read(DS_ANIM_SUB_MASK);
            uint16_t end = vm.ds_read(DS_ANIM_SLOT_END);
            if (mask_val != 0) {
                uint16_t mdi = mask_val;
                do {                                          // loc_13106
                    ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                    if (sub.u16(OBJ_SUB_CLASS) & mdi) {   // 0x54D: sub-sprite class mask (unnamed)
                        uint8_t frm = vm.es[anim_bx++];
                        uint16_t offset = (uint16_t)(frm * 72);
                        sub.w16(OBJ_SPRITE_OFF, cx + offset);
                        sub.w16(OBJ_DIRTY_MODE, 0x202);
                    }
                    si += 2;
                } while ((int16_t)si < (int16_t)end);
            } else {
                do {                                          // loc_13132
                    ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                    uint8_t frm = vm.es[anim_bx++];
                    uint16_t offset = (uint16_t)(frm * 72);
                    sub.w16(OBJ_SPRITE_OFF, cx + offset);
                    sub.w16(OBJ_DIRTY_MODE, 0x202);
                    si += 2;
                } while ((int16_t)si < (int16_t)end);
            }
            return true;
        }

        case 0x34DC: { // [20] loc_134dc: Sprite data decompression. 1 byte.
            // Full decompression into v2 shadow sprite buffer.
            uint16_t si_s = vm.ds_read(DS_ANIM_SLOT);
            uint16_t obj_d = vm.global_r(DS_CUR_OBJ);
            uint8_t spr_idx = vm.es[anim_bx] & 0xFF;
            anim_bx += 1;

            // Skip if same sprite already loaded.
            // №41: orig 0x34F0 is a WORD compare — CMP bx,[di+191Dh] with
            // bx = byte (0..255). After cmd17 sets [191D]=0xFFFF, frame 0xFF
            // must NOT match (0x00FF != 0xFFFF) — a byte-vs-byte compare did.
            ObjRef self{vm, obj_d}, subs{vm, si_s};
            if ((uint16_t)spr_idx == self.u16(OBJ_CUR_SPRITE_IDX)) {
                static int _skip = 0;
                if (_skip++ < 5) fprintf(stderr, "V2-134DC-SKIP[%d]: si=%04X spr=%02X same as 191D\n",
                                          _skip, si_s, spr_idx);
                return true;
            }
            self.w16(OBJ_CUR_SPRITE_IDX, spr_idx);
            subs.w16(OBJ_DIRTY_MODE, 0x202); // dirty

            // Source setup: ds = [si+0B4Dh], si = [si+0A4Dh], then 3520 add si, [bx+si] with bx = frame*2 — the
            // frame's word of the table at the stream's base, added to si in 16 bits. The bytes are read where the
            // original's memory has them (engine/memory.h: the offsets wrap at 64K, an address past the segment's
            // allocation is the next one's).
            uint16_t src_seg_val = ObjRef{vm, si_s}.u16(OBJ_SUB_SRC_SEG);
            uint16_t src_base = ObjRef{vm, si_s}.u16(OBJ_SUB_SRC_BASE);
            uint16_t lookup = v2_far_get16(src_seg_val, (uint16_t)(spr_idx * 2 + src_base));
            V2FarCursor src(src_seg_val, (uint16_t)(src_base + lookup), false);   // ds:si of the LODSBs

            // Destination setup in v2 shadow sprite buffer
            uint16_t dst_seg = subs.u16(OBJ_SPRITE_SEG);
            uint16_t dst_off = subs.u16(OBJ_SPRITE_OFF) - 1;
            [[maybe_unused]] uint32_t dst_abs = ((uint32_t)dst_seg << 4) + dst_off;

            // Resolve destination to correct shadow buffer via v2_resolve_segment.
            // dst_seg may be the sprite segment (0x2E73) OR another segment (gs_tiledata etc.)
            uint8_t* dst_base = v2_resolve_segment(dst_seg);
            if (!dst_base) return true;
            V2FarCursor dst(dst_seg, dst_off, true);                              // es:di of the STOSBs (34FC mov di,[si+84Dh] / dec di)
            uint8_t flags = (0x70 & (uint8_t)subs.u16(OBJ_SPRITE_FLAGS)) | 0x80;
            // Trace: identify if this invocation hits offset 0x2000 in GS_tiledata
            { static int _trace = 0;
              uint16_t gs_seg_now = vm.ds_read(DS_SEG_TILEDATA);
              bool is_gs = (dst_seg == gs_seg_now) && (dst_base == v2_vm_shadow_gs_tiledata);
              if (_trace < 30 && is_gs && dst_off >= 0x1F00 && dst_off <= 0x2100) {
                  _trace++;
                  fprintf(stderr, "V2-134DC-TRACE[%d]: si=%04X spr=%02X dst_seg=%04X dst_off=%04X (writes ~0x2000 in shadow GS)\n",
                          _trace, si_s, spr_idx, dst_seg, dst_off);
              }
            }

            // Decompress 128 strips
            // Each strip: 1 mask byte + up to 8 data bytes
            // Mask bit=0 → write 0 (transparent)
            // Mask bit=1 (first after 0 or first): read source byte, split nibbles
            //   Write first nibble | flags, save second
            // Mask bit=1 (consecutive): write saved second nibble | flags
            for (int strip = 0; strip < 128; strip++) {
                uint8_t mask = src.get();
                dst.put(mask);

                uint8_t ah_save = 0; // saved second nibble
                bool have_second = false; // have pending second nibble

                for (int bit = 7; bit >= 0; bit--) {
                    if (mask & (1 << bit)) {
                        if (!have_second) {
                            // Read new byte, split into two nibbles
                            uint8_t data = src.get();
                            // Original: SHL ax,4; SHR al,4; XCHG ah,al; OR ax,dx
                            // data=0xAB → ax=0x00AB → SHL4=0x0AB0 → SHR al,4=0x0A0B
                            // XCHG=0x0B0A → OR dx → ah=0x0B|flags, al=0x0A|flags
                            uint8_t lo = (data & 0x0F) | flags;
                            uint8_t hi = (data >> 4) | flags;
                            dst.put(hi);
                            ah_save = lo;
                            have_second = true;
                        } else {
                            // Use saved second nibble
                            dst.put(ah_save);
                            have_second = false;
                        }
                    } else {
                        dst.put(0);
                        // After a 0, the next 1 reads new byte (have_second stays as is)
                    }
                }
            }
            return true;
        }

        case 0x3288: { // [12] loc_13288: Set palette/layer bits (4-6) in sub-sprite flags.
            // Original: di = cmd*2 from dispatch loop (MOV di, es:[bx]; AND di, 0xFF; SHL di, 1).
            // Masked path: TEST [di+54Dh], dx is a GATE on one fixed sub-sprite (di from dispatch).
            //   If gate passes: read byte, set bits on current si. Loop si through all sub-sprites.
            //   If gate fails: skip (no byte read). Still advance si.
            // Unmasked: read 1 byte PER sub-sprite, set bits for each.
            // BOTH slot loops are DO-WHILE in orig (loc_13297/loc_132BA:
            // body first, ADD si,2 / CMP si,[80h] / JL) — >=1 iteration.
            uint16_t di_dispatch = (uint16_t)cmd * 2; // di = cmd*2 from original dispatch
            uint16_t si = vm.ds_read(DS_ANIM_SLOT);
            uint16_t end = vm.ds_read(DS_ANIM_SLOT_END);
            if (vm.ds_read(DS_ANIM_SUB_MASK) != 0) {
                // Masked: gate test on [di+54Dh] where di = cmd*2 (FIXED, not iterating)
                uint16_t dx = vm.ds_read(DS_ANIM_SUB_MASK);
                do {                                          // loc_13297
                    ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                    if (ObjRef{vm, di_dispatch}.u16(OBJ_SUB_CLASS) & dx) {   // 0x54D: sub-sprite class mask (unnamed, dispatch gate)
                        uint8_t val = vm.es[anim_bx++];
                        uint16_t bits = ((uint16_t)val << 3) & 0x70;
                        sub.w16(OBJ_SPRITE_FLAGS, (sub.u16(OBJ_SPRITE_FLAGS) & 0xFF8F) | bits);
                    }
                    si += 2;
                } while ((int16_t)si < (int16_t)end);
            } else {
                // Unmasked: 1 byte PER sub-sprite (NO dirty write — original has none)
                do {                                          // loc_132BA
                    ObjRef sub{vm, si};   // #38: sub-sprite slot view (cursor si)
                    uint8_t val = vm.es[anim_bx++];
                    uint16_t bits = ((uint16_t)val << 3) & 0x70;
                    sub.w16(OBJ_SPRITE_FLAGS, (sub.u16(OBJ_SPRITE_FLAGS) & 0xFF8F) | bits);
                    si += 2;
                } while ((int16_t)si < (int16_t)end);
            }
            return true;
        }

        case 0x32DF: { // [21] sub_132df: Sprite type/data setup. 1 byte.
            // Original: di=ds:0x7C; si=byte*2; ax=cs:[si+0x32D7];
            // if si==0: si=1; byte_1339e=0; if si>4: si=2, byte_1339e=0xFF
            // Loop sub-sprites: set type (ds:[di+0x44D] & 0xFFF8 | si/2)
            // set height (ds:[di+0xC4D] = ax)
            // if byte_1339e: reset data ptr (ds:[di+0x84D] = ds:[di+0xA4D]+1)
            uint16_t di_s = vm.ds_read(DS_ANIM_SLOT);
            uint8_t type_byte = vm.es[anim_bx++] & 0xFF;
            uint16_t si_v = type_byte * 2;

            // Lookup height from cs:[si+0x32D7]
            uint16_t ax_height = *(uint16_t*)(vm.cs_base + 0x32D7 + si_v);

            // Original: if si==0 → si=1. if si>4 → si=2, byte_1339e=0xFF
            if (si_v == 0) si_v = 1;
            bool reset_data = false;
            if ((int16_t)si_v > 4) {
                si_v = 2;
                reset_data = true;
            }
            uint16_t type_val = si_v; // OR directly with si (NOT si/2!)

            uint16_t mask_v = vm.ds_read(DS_ANIM_SUB_MASK);
            uint16_t end_di = vm.ds_read(DS_ANIM_SLOT_END);

            // №42: orig loops loc_13316 (masked) / loc_1335F (unmasked) are
            // DO-WHILE — body runs once even on an empty [7C,80) window.
            if (mask_v != 0) {
                // Masked: only matching sub-sprites
                do {                                          // loc_13316
                    ObjRef sub{vm, di_s};
                    if (sub.u16(OBJ_SUB_CLASS) & mask_v) {   // 0x54D: class mask (unnamed)
                        sub.w16(OBJ_STRIP_COUNT, ax_height);
                        sub.w16(OBJ_SPRITE_FLAGS, (sub.u16(OBJ_SPRITE_FLAGS) & 0xFFF8) | type_val);
                        sub.w16(OBJ_DIRTY_MODE, 0x202);
                        if (reset_data) {
                            uint16_t d = sub.u16(OBJ_SUB_SRC_BASE) + 1;   // 0x0A4D: sprite source base (unnamed)
                            sub.w16(OBJ_SPRITE_OFF, d);
                            vm.ds_write(vm.global_r(DS_CUR_OBJ) + OBJ_SPRITE_BASE, d);  // cur_obj (global), not the sub
                            sub.w16(OBJ_SPRITE_SEG, sub.u16(OBJ_SUB_SRC_SEG));   // 0x0B4D: sprite source seg (unnamed)
                        }
                    }
                    di_s += 2;
                } while ((int16_t)di_s < (int16_t)end_di);
            } else {
                // Unmasked: all sub-sprites. Original loops loc_1335f→loc_13381→loop.
                // reset_data check is INSIDE the loop (per sub-sprite, not just first).
                do {                                          // loc_1335F
                    ObjRef sub{vm, di_s};
                    if (reset_data) {
                        uint16_t d = sub.u16(OBJ_SUB_SRC_BASE) + 1;   // 0x0A4D: sprite source base (unnamed)
                        sub.w16(OBJ_SPRITE_OFF, d);
                        vm.ds_write(vm.global_r(DS_CUR_OBJ) + OBJ_SPRITE_BASE, d);  // cur_obj (global)
                        sub.w16(OBJ_SPRITE_SEG, sub.u16(OBJ_SUB_SRC_SEG));   // 0x0B4D: sprite source seg (unnamed)
                    }
                    sub.w16(OBJ_STRIP_COUNT, ax_height);
                    sub.w16(OBJ_SPRITE_FLAGS, (sub.u16(OBJ_SPRITE_FLAGS) & 0xFFF8) | type_val);
                    sub.w16(OBJ_DIRTY_MODE, 0x202);
                    di_s += 2;
                } while ((int16_t)di_s < (int16_t)end_di);
            }
            return true;
        }

        case 0x3480: // [16] XOR flags 0x200 on sub-sprites. 0 bytes.
        case 0x3485: // [17] XOR flags 0x400
        case 0x348A: { // [18] XOR flags 0x600
            // Shared handler: ax = 0x200/0x400/0x600 depending on entry
            uint16_t xor_val = (handler == 0x3480) ? 0x200 : (handler == 0x3485) ? 0x400 : 0x600;
            uint16_t si_f = vm.ds_read(DS_ANIM_SLOT);
            uint16_t mask_f = vm.ds_read(DS_ANIM_SUB_MASK);
            uint16_t end_f = vm.ds_read(DS_ANIM_SLOT_END);
            // №42: orig loops loc_1349C (masked) / loc_134B6 (unmasked) are
            // DO-WHILE (body first, ADD si,2 / CMP si,[80h] / JL) — at least
            // one iteration even when [7Ch] >= [80h].
            if (mask_f != 0) {
                do {                                          // loc_1349C
                    ObjRef sub{vm, si_f};
                    if (sub.u16(OBJ_SUB_CLASS) & mask_f) {   // 0x54D: class mask (unnamed)
                        sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) ^ xor_val);
                        sub.w16(OBJ_DIRTY_MODE, 0x202);
                    }
                    si_f += 2;
                } while ((int16_t)si_f < (int16_t)end_f);
            } else {
                do {                                          // loc_134B6
                    ObjRef sub{vm, si_f};
                    sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) ^ xor_val);
                    sub.w16(OBJ_DIRTY_MODE, 0x202);
                    si_f += 2;
                } while ((int16_t)si_f < (int16_t)end_f);
            }
            return true;
        }

        case 0x341F: { // [19] Set sub-sprite mask (ds:[si+0x54D]). Variable bytes.
            // Reads 1 byte per sub-sprite (masked or all)
            uint16_t si_m = vm.ds_read(DS_ANIM_SLOT);
            uint16_t mask_m = vm.ds_read(DS_ANIM_SUB_MASK);
            uint16_t end_m = vm.ds_read(DS_ANIM_SLOT_END);
            // №42: orig loops loc_1342E (masked) / loc_13449 (unmasked) are
            // DO-WHILE — body runs once even on an empty [7C,80) window.
            if (mask_m != 0) {
                do {                                          // loc_1342E
                    ObjRef sub{vm, si_m};
                    if (sub.u16(OBJ_SUB_CLASS) & mask_m) {
                        uint8_t val = vm.es[anim_bx++] & 0xFF;
                        sub.w16(OBJ_SUB_CLASS, val);
                    }
                    si_m += 2;
                } while ((int16_t)si_m < (int16_t)end_m);
            } else {
                do {                                          // loc_13449
                    ObjRef sub{vm, si_m};
                    uint8_t val = vm.es[anim_bx++] & 0xFF;
                    sub.w16(OBJ_SUB_CLASS, val);
                    si_m += 2;
                } while ((int16_t)si_m < (int16_t)end_m);
            }
            return true;
        }

        case 0x346F: // [26] End animation — bx=0xFFFF, exit
            anim_bx = 0xFFFF;
            return false;


        case 0x356E: { // [23] loc_1356e: Sprite resource lookup. 2 bytes consumed.
            // Search resource table, set sprite data pointers for all sub-sprites.
            uint16_t si_r = vm.ds_read(DS_ANIM_SLOT);
            uint16_t res_id = *(uint16_t*)(vm.es + anim_bx); anim_bx += 2;
            // Search ds:[di+0x124D] table (same as sub_12F82 but different base)
            uint16_t di_r = 0;
            for (; di_r < 0x40; di_r += 2) {
                if (vm.ds_read(di_r + DS_ANIM_CHUNK_IDS) == res_id) break;
            }
            if (di_r >= 0x40) {
                // the level loads no such anim chunk: the object takes entry 0's sprites —
                // reported for the content checks (the original has a few such dormant
                // lookups of its own; content_check.py lists them, v2_content_miss_report)
                v2_content_miss_report("V2-ANIM-RES-MISS", vm.shadow,
                                       ObjRef{vm, (uint16_t)vm.global_r(DS_CUR_OBJ)}.u16(OBJ_ANIM_IDX), res_id, 0xFFFF);
                di_r = 0; // not found → use entry 0
            }
            // Get resource info
            uint16_t base_off = vm.ds_read(di_r + DS_ANIM_CHUNK_OFF);
            uint16_t base_seg = vm.ds_read(di_r + DS_ANIM_CHUNK_SEG);
            uint16_t sprite_seg = vm.ds_read(DS_SEG_TILEDATA);
            // Loop sub-sprites.
            // №42: orig loop loc_1358C is a DO-WHILE (entered by fallthrough
            // from the search) — body runs once even on an empty [7C,80) window.
            uint16_t end_r = vm.ds_read(DS_ANIM_SLOT_END);
            do {                                              // loc_1358C
                ObjRef sub{vm, si_r};
                sub.w16(OBJ_SUB_SRC_BASE, base_off);   // 0x0A4D: sprite source base (unnamed)
                sub.w16(OBJ_SUB_SRC_SEG, base_seg);   // 0x0B4D: sprite source seg (unnamed)
                sub.w16(OBJ_SPRITE_SEG, sprite_seg);
                // Data ptr: bp = ds:[(si-0x30)-0x78E4] — addr typically outside shadow, use real DS
                uint16_t bp_addr = (uint16_t)((si_r - 0x30) - 0x78E4);
                // vm.ds points to either real DS or ds_before snapshot (in replay).
                // For addresses outside shadow range, MUST read from real DS.
                // Use ds_read which handles shadow/real split correctly.
                uint16_t data_ptr = *(uint16_t*)(vm.shadow +bp_addr);
                sub.w16(OBJ_SPRITE_OFF, data_ptr);
                sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) | 0x0A);
                vm.ds_write_b(si_r + OBJ_DIRTY_MODE, 2);
                si_r += 2;
            } while ((int16_t)si_r < (int16_t)end_r);
            // After loop: reset sprite dedup index
            uint16_t di_obj = vm.global_r(DS_CUR_OBJ);
            ObjRef self{vm, di_obj};
            self.w16(OBJ_CUR_SPRITE_IDX, 0xFFFF);
            return true;
        }

        case 0x339F: { // [24] OR flag 0x4000 + set dirty byte. 0 bytes.
            uint16_t si_o = vm.ds_read(DS_ANIM_SLOT);
            uint16_t mask_o = vm.ds_read(DS_ANIM_SUB_MASK);
            uint16_t end_o = vm.ds_read(DS_ANIM_SLOT_END);
            // №42: orig loops loc_133AE (masked) / loc_133C9 (unmasked) are
            // DO-WHILE — body runs once even on an empty [7C,80) window.
            if (mask_o != 0) {
                do {                                          // loc_133AE
                    ObjRef sub{vm, si_o};
                    if (sub.u16(OBJ_SUB_CLASS) & mask_o) {   // 0x54D: class mask (unnamed)
                        sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) | 0x4000);
                        vm.ds_write_b(si_o + OBJ_DIRTY_CNT, 2);
                    }
                    si_o += 2;
                } while ((int16_t)si_o < (int16_t)end_o);
            } else {
                do {                                          // loc_133C9
                    ObjRef sub{vm, si_o};
                    sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) | 0x4000);
                    vm.ds_write_b(si_o + OBJ_DIRTY_CNT, 2);
                    si_o += 2;
                } while ((int16_t)si_o < (int16_t)end_o);
            }
            return true;
        }

        case 0x33DE: { // [25] AND flags 0x9FFF (clear bits 13-14) + set dirty. 0 bytes.
            uint16_t si_a = vm.ds_read(DS_ANIM_SLOT);
            uint16_t mask_a = vm.ds_read(DS_ANIM_SUB_MASK);
            uint16_t end_a = vm.ds_read(DS_ANIM_SLOT_END);
            // №42: orig loops loc_133ED (masked) / loc_13409 (unmasked) are
            // DO-WHILE — body runs once even on an empty [7C,80) window.
            if (mask_a != 0) {
                do {                                          // loc_133ED
                    ObjRef sub{vm, si_a};
                    if (sub.u16(OBJ_SUB_CLASS) & mask_a) {   // 0x54D: class mask (unnamed)
                        sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) & 0x9FFF);
                        sub.w16(OBJ_DIRTY_MODE, 2);
                    }
                    si_a += 2;
                } while ((int16_t)si_a < (int16_t)end_a);
            } else {
                do {                                          // loc_13409
                    ObjRef sub{vm, si_a};
                    sub.w16(OBJ_SPRITE_FLAGS, sub.u16(OBJ_SPRITE_FLAGS) & 0x9FFF);
                    sub.w16(OBJ_DIRTY_MODE, 2);
                    si_a += 2;
                } while ((int16_t)si_a < (int16_t)end_a);
            }
            return true;
        }

        default: {
            if (v2_fntest_vm_soft) {
                fprintf(stderr, "V2-ANIM-SOFT: cmd=%02X handler=%04X bx=%04X\n",
                        cmd, handler, anim_bx);
                // fn-test: a cmd past the 27-entry anim table means the oracle
                // dispatched through garbage beyond off_30BC6 — a register-
                // history/model boundary like the ch6/7 escapes, not a v2
                // divergence. Mark 3 (GUARD skip); real replays still FATAL.
                v2_fntest_vm_soft = (cmd > 0x1A) ? 3 : 2;
                return false;
            }
            fprintf(stderr, "FATAL: unimplemented anim cmd 0x%02X (handler=0x%04X) obj=%d pc=%04X\n",
                cmd, handler, vm.obj, vm.pc);
            need_quit = true; SDL_Delay(50); _exit(1);
        }
    } // end switch
    return true; // default: continue
}

// sub_1303a: setup globals → run anim interpreter → copy results back
void v2_vm_anim_interp_1303a(V2VM& vm) {
    uint16_t di = vm.global_r(DS_CUR_OBJ);
    uint16_t anim_bx = ObjRef{vm, di}.u16(OBJ_ANIM_PC);
    if (anim_bx == 0xFFFF) return;

    // Debug: log anim frame entry for problematic cases
    static bool anim_debug = false;
    if (!anim_debug && vm.obj == 0) {
        uint8_t first_byte = vm.es[anim_bx];
        if (first_byte > 0x1A) {
            anim_debug = true;
            printf("V2-VM: anim frame entry: obj=%d anim_bx=0x%04X first_byte=0x%02X timer(0x78)=0x%04X timer_saved(OBJ_ANIM_TIMER)=0x%04X\n",
                   vm.obj, anim_bx, first_byte, vm.ds_read(DS_ANIM_TIMER), ObjRef{vm, di}.u16(OBJ_ANIM_TIMER));
            printf("  es=%p code_seg=0x%04X\n", (void*)vm.es,
                   ObjRef{vm, di}.u16(OBJ_CODE_SEG));
        }
    }

    vm.ds_write(DS_ANIM_TIMER, ObjRef{vm, di}.u16(OBJ_ANIM_TIMER));
    vm.ds_write(DS_ANIM_CONT, ObjRef{vm, di}.u16(OBJ_ANIM_CONT));
    vm.ds_write(DS_ANIM_SLOT, ObjRef{vm, di}.u16(OBJ_SUB_SLOT));
    vm.ds_write(DS_ANIM_SLOT_END, ObjRef{vm, di}.u16(OBJ_SUB_END));
    vm.ds_write(DS_ANIM_SUB_MASK, 0);

    v2_vm_run_anim_frame(vm, anim_bx);

    ObjRef{vm, di}.w16(OBJ_ANIM_PC, anim_bx);
    ObjRef{vm, di}.w16(OBJ_ANIM_TIMER, vm.ds_read(DS_ANIM_TIMER));
    ObjRef{vm, di}.w16(OBJ_ANIM_CONT, vm.ds_read(DS_ANIM_CONT));
}

// 0x2F (sub_13031): Animation update. 0 bytes. PUSH bx, calls, POP bx.
// sub_135cf: velocity/bounds update after animation frame.
// Clamps velocity to max values, applies flip, adds to velocity accumulators.
void v2_vm_anim_tail_135cf(V2VM& vm) {
    uint16_t di = vm.global_r(DS_CUR_OBJ);
    ObjRef self{vm, di};
    // Check if update needed
    if (self.u16(OBJ_ANIM_TABLE) != 0xFFFF) return;

    // Add scroll delta if flags set
    if (self.flags() & 0x8000) {
        self.w16(OBJ_ANIM_DY, self.u16(OBJ_ANIM_DY) + vm.ds_read(DS_ANIM_SCROLL_DY));
    }
    if (self.flags() & 0x4000) {
        self.w16(OBJ_ANIM_DX, self.u16(OBJ_ANIM_DX) + vm.ds_read(DS_ANIM_SCROLL_DX));
    }

    // Clamp X velocity (164D) to ±[178D]. The negative arm is NEG / CMP /
    // JL keep / NEG back — 8086 NEG leaves 0x8000 unchanged, so vx = -32768
    // stays -32768 (divergence #38: C `-vx` promotes to +32768 and clamped).
    int16_t vx = self.i16(OBJ_ANIM_DX);
    int16_t max_vx = self.i16(OBJ_VEL_X_MAX);
    if (vx >= 0) {                                   // 0x35fc JL
        if (vx >= max_vx) vx = max_vx;               // 0x3602 JL keep
    } else {
        int16_t nx = (int16_t)(uint16_t)(0u - (uint16_t)vx);   // 0x360a NEG
        if (nx >= max_vx) nx = max_vx;               // 0x3610 JL keep
        vx = (int16_t)(uint16_t)(0u - (uint16_t)nx); // 0x3616 NEG
    }
    self.w16(OBJ_ANIM_DX, (uint16_t)vx);             // 0x3618

    // Clamp Y velocity (1675) to ±[17B5] — same NEG shape.
    int16_t vy = self.i16(OBJ_ANIM_DY);
    int16_t max_vy = self.i16(OBJ_VEL_Y_MAX);
    if (vy >= 0) {                                   // 0x3623 JL
        if (vy >= max_vy) vy = max_vy;               // 0x3629 JL keep
    } else {
        int16_t ny = (int16_t)(uint16_t)(0u - (uint16_t)vy);   // 0x3631 NEG
        if (ny >= max_vy) ny = max_vy;               // 0x3637 JL keep
        vy = (int16_t)(uint16_t)(0u - (uint16_t)ny); // 0x363d NEG
    }
    self.w16(OBJ_ANIM_DY, (uint16_t)vy);             // 0x363f

    // Apply velocity to accumulators with flip (NEG shape: 0x8000 stays).
    uint16_t dx_acc = (self.flags() & 0x40)
        ? (uint16_t)(0u - (uint16_t)vx) : (uint16_t)vx;   // 0x3643/0x3655
    self.w16(OBJ_VEL_X, self.u16(OBJ_VEL_X) + dx_acc);    // 0x3657
    uint16_t dy_acc = (self.flags() & 0x80)
        ? (uint16_t)(0u - (uint16_t)vy) : (uint16_t)vy;   // 0x365b/0x366d
    self.w16(OBJ_VEL_Y, self.u16(OBJ_VEL_Y) + dy_acc);    // 0x366f
}
