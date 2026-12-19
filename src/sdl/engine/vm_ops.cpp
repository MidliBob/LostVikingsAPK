// vm_ops.cpp — the script VM's opcodes: the table of the 216 handlers, what the handlers share — the operand readers,
// the off_30C98 / off_30CA2 dispatchers, the branch tails — and the control-flow opcodes.
#include <cstdint>
#include <cstdio>
#ifndef _WIN32
#include <unistd.h>    // _exit, close, syscall — some libcs pull these in transitively, Ubuntu's does not.
#endif
#include <SDL2/SDL.h>
#include "engine/vm_ops.h"
#include "engine/fntest.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/sound.h"
#include "engine/vm_collision.h"
#include "engine/vm_core.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "engine/vm_ops_compare.h"
#include "engine/vm_ops_logic.h"
#include "engine/vm_ops_sound.h"
#include "render.h"
#include "v2_ds_layout.h"
#include "v2_fn_test.h"
#include "v2_gamestate.h"
#include "v2_obj_view.h"
#include "v2_render_funcs.h"
#include "verify/coverage.h"
#include "verify/psnap.h"

// sub_141f7/fb/ff/4203 (seg000): Skip N bytes stubs. DEAD CODE (0 callers, not in any dispatch table).
// Verified with seg000 lines 8720-8747. ADD bx, N; RETN.
// Implemented below (v2_vm_skip2_141f7 .. v2_vm_skip10_14203).

// ============================================================================
// Control flow opcodes
// ============================================================================

// 0x00: Yield — save PC to v2 state, exit VM loop
// Exact replica of sub_142b7: POP ax; si = ds:0x42; [si+0x132D] = bx; RETN
// sub_141f7/fb/ff/4203: Skip N bytes stubs. DEAD CODE.
[[maybe_unused]] static void v2_vm_skip2_141f7(V2VM& vm) { vm.pc += 2; }   // ADD bx, 2; RETN
[[maybe_unused]] static void v2_vm_skip3_141fb(V2VM& vm) { vm.pc += 3; }   // ADD bx, 3; RETN
[[maybe_unused]] static void v2_vm_skip8_141ff(V2VM& vm) { vm.pc += 8; }   // ADD bx, 8; RETN
[[maybe_unused]] static void v2_vm_skip10_14203(V2VM& vm) { vm.pc += 0xA; } // ADD bx, 0Ah; RETN

static void v2_vm_op_yield(V2VM& vm) {
    uint16_t si = vm.global_r(DS_CUR_OBJ);
    ObjRef{vm, si}.w16(OBJ_PC, vm.pc);  // write PC to shadow DS, exactly like original
    vm.running = false;
}

// 0x01: NOP
static void v2_vm_op_nop(V2VM& vm) {
    (void)vm;
}

// 0x03: Jump — read word, set as new PC
static void v2_vm_op_jump(V2VM& vm) {
    vm.pc = *(uint16_t*)(vm.es + vm.pc);
}
// Channels 6/7 at sites whose stack top (after the POP of the site's return
// word) is a DATA word (the PUSHed mode) or a register-history-dependent
// continuation: the orig RETNs into arbitrary code / writes stale registers
// to DS — not representable in the register-less v2. The DS effect of the
// channel itself (site-ret-ip write + byte consumption) HAS already been
// applied by the dispatcher before this guard fires.
void v2_vm_ch67_ub_guard(V2VM& vm, const char* site) {
    if (v2_fntest_vm_soft) {
        fprintf(stderr, "V2-CH67-SOFT: %s\n", site);
        v2_fntest_vm_soft = 3;   // fn-test: model-gap skip (runner counts separately)
        return;
    }
    fprintf(stderr, "FATAL: off_30C98 ch6/7 at %s — orig RETNs onto a data word "
            "(jump into arbitrary code / stale-register DS write), "
            "non-representable in v2\n", site);
    need_quit = true; SDL_Delay(50); _exit(1);
}

// 0x05 = sub_142c1 (same as call-jump): save alt_pc, then jump
static void v2_vm_op_save_alt_pc(V2VM& vm) {
    v2_vm_do_call_jump(vm);
}

// ============================================================================
// Runtime sub-dispatch: read function pointer from DS table, map to v2 handler.
// Tables: off_30BC6 (ds:0x86E6), off_30C8E (ds:0x87AE), off_30CA2 (ds:0x87C2)
// Each entry is a CS offset (uint16_t). We map known offsets to v2 handlers.
// Unknown offsets → log and stop.
// ============================================================================

// Forward declare sub-dispatch handlers
static void v2_vm_subdispatch_unimpl(V2VM& vm, uint16_t cs_addr);

// Dispatch through a runtime table. Reads entry from real DS.
// table_ds_offset = DS offset of the dispatch table
// index = entry index (NOT multiplied by 2 — we do it here)
void v2_vm_runtime_dispatch(V2VM& vm, uint16_t table_ds_offset, uint16_t index) {
    uint16_t cs_addr = *(uint16_t*)(vm.shadow +table_ds_offset + index * 2);

    // Map CS address to v2 handler
    switch (cs_addr) {
    // off_30C8E entries:
    case 0x42CF: // sub_142cf — jump (bx = es:[bx])
        v2_vm_do_jump(vm);
        break;

    case 0x44E9: // loc_144e9: no carry → skip 2, carry → jump
        if (vm.carry)
            v2_vm_do_jump(vm);
        else
            vm.pc += 2;
        break;

    case 0x44F3: // loc_144f3: carry → skip 2, no carry → jump
        if (vm.carry)
            vm.pc += 2;
        else
            v2_vm_do_jump(vm);
        break;

    default:
        v2_vm_subdispatch_unimpl(vm, cs_addr);
        break;
    }
}

static void v2_vm_subdispatch_unimpl(V2VM& vm, uint16_t cs_addr) {
    static bool logged[0x10000] = {};
    if (!logged[cs_addr]) {
        printf("V2-VM: unimplemented sub-dispatch cs:0x%04X obj=%d\n", cs_addr, vm.obj);
        logged[cs_addr] = true;
    }
    // Can't continue — unknown handler may consume unknown bytes
    vm.running = false;
}

// 0x0F (sub_1431c): Exit VM + set flag ds:0x334 |= 1. Same as yield.
// 0x0F = sub_1431c: [si+0x132D] = bx; OR [si+0x1585], 0x200; POP ax; RETN
void v2_vm_op_exit_with_flag(V2VM& vm) {
    { static int _vc = 0; if (++_vc <= 10)
        fprintf(stderr, "V2-op_0F[%d]: pre=%d post=%d rec=%d obj=%d pc=%04X 334before=%04X\n",
            _vc, v2_dbg_pre_vm_iter, v2_dbg_post_vm_iter, v2_orig_post_vm_frame,
            vm.obj, vm.pc, v2gs(vm.shadow).frame_flags()); }
    v2gs(vm.shadow).frame_flags(v2gs(vm.shadow).frame_flags() | (1));
    vm.running = false;
}

// Generic skip helpers (used by various opcodes)
[[maybe_unused]] static void v2_vm_op_skip1(V2VM& vm) { vm.pc += 1; }
[[maybe_unused]] static void v2_vm_op_skip2(V2VM& vm) { vm.pc += 2; }
[[maybe_unused]] static void v2_vm_op_skip3(V2VM& vm) { vm.pc += 3; }

// --- Field operation helpers (for 0x61-0xBB range) ---
// Pattern A address: indexed byte → off_30CA2 lookup → + [si+0x1995] → addr
uint16_t v2_field_addr_A(V2VM& vm) {
    uint8_t idx = vm.read_u8();
    uint16_t off = *(uint16_t*)(vm.shadow +(uint16_t)(idx - LUT_FIELD_OFF));
    uint16_t si = vm.global_r(DS_CUR_OBJ);
    uint16_t di = (uint16_t)(off + ObjRef{vm, si}.u16(OBJ_PARTNER));
    vm.si_track = si;               // orig: MOV si,ds:42h
    vm.di_track = di;               // orig: slot address left in DI (task #15)
    return di;
}
// Pattern B address: indexed byte → off_30CA2 lookup → + ds:0x42 → addr
uint16_t v2_field_addr_B(V2VM& vm) {
    uint8_t idx = vm.read_u8();
    uint16_t off = *(uint16_t*)(vm.shadow +(uint16_t)(idx - LUT_FIELD_OFF));
    return (uint16_t)(off + vm.global_r(DS_CUR_OBJ));
}
// Direct address: 2-byte literal address from bytecode
[[maybe_unused]] static uint16_t v2_field_addr_D(V2VM& vm) {
    return vm.read_u16();
}

// 0x06: Load saved alt PC — from v2 state
// 0x06 = sub_142d3: si = ds:0x42; bx = [si+0x137D]
static void v2_vm_op_load_alt_pc(V2VM& vm) {
    uint16_t si = vm.global_r(DS_CUR_OBJ);
    vm.pc = ObjRef{vm, si}.u16(OBJ_ALT_PC);  // read alt_pc from shadow DS
}

// Units 110-112: sub_15473 / sub_15470 (getter dispatch) / sub_154bf (setter).
int32_t v2_fntest_call_getter(uint8_t* test_shadow, uint16_t pc, uint16_t ax_mode, int shr3) {
    v2_vm_init_table();
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    vm.es = v2_resolve_segment(0x4000, test_shadow);
    vm.cs_base = v2_m2c_base ? v2_m2c_base + 0x1A20 : nullptr;
    vm.obj = v2gs(test_shadow).cur_obj();
    vm.pc = pc; vm.running = true;
    uint8_t mode = (uint8_t)((shr3 ? (ax_mode >> 3) : ax_mode) & 7);
    bool intr = false;
    uint16_t ax = v2_vm_dispatch_30C98(vm, mode, 0xFFF0, &intr);
    int32_t out = ((int32_t)vm.pc << 1) | (intr ? 1 : 0);
    out = (out << 16) | ax;
    v2_replay_verify_active = saved_rv;
    v2_vm_acc_base = saved_acc;
    return out;
}
int32_t v2_fntest_call_setter(uint8_t* test_shadow, uint16_t pc, uint16_t value, uint16_t ax_mode) {
    v2_vm_init_table();
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    int saved_soft = v2_fntest_vm_soft;
    v2_fntest_vm_soft = 1;
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    vm.es = v2_resolve_segment(0x4000, test_shadow);
    vm.cs_base = v2_m2c_base ? v2_m2c_base + 0x1A20 : nullptr;
    vm.obj = v2gs(test_shadow).cur_obj();
    vm.pc = pc; vm.running = true;
    v2_vm_setter_154bf(vm, value, (uint8_t)(ax_mode & 7));
    int32_t out = (int32_t)vm.pc;
    v2_replay_verify_active = saved_rv;
    v2_fntest_vm_soft = saved_soft;
    v2_vm_acc_base = saved_acc;
    return out;
}

// Units 106-109: bit-test core family wrappers.
static int32_t v2_fntest_bittest_common(uint8_t* test_shadow, uint16_t pc, int which) {
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    vm.es = v2_resolve_segment(0x4000 /*FT_VM_TESTSEG*/, test_shadow);
    vm.cs_base = v2_m2c_base ? v2_m2c_base + 0x1A20 : nullptr;
    vm.obj = v2gs(test_shadow).cur_obj();
    vm.pc = pc; vm.running = true;
    uint16_t ax = 0;
    switch (which) {
    case 0: ax = v2_vm_bittest_153ea(vm); break;
    case 1: ax = v2_vm_bittest_15403(vm); break;
    case 2: ax = v2_vm_bittest_1542a(vm); break;
    default: ax = v2_vm_bittest_15445(vm); break;
    }
    int32_t out = ((int32_t)vm.pc << 1) | (int32_t)(ax & 1);
    v2_replay_verify_active = saved_rv;
    v2_vm_acc_base = saved_acc;
    return out;
}
int32_t v2_fntest_call_bittest(uint8_t* test_shadow, uint16_t pc, int which) {
    return v2_fntest_bittest_common(test_shadow, pc, which);
}

// Wave B1b: channel getters (sub_1547e/15485/1549a/154a3 mirrors). The unit
// plants the byte stream in the FT_VM_TESTSEG zone of m2c::m; the oracle
// reads it via v2_fntest_es_override, v2 via vm.es pointed at the same zone.
void v2_fntest_call_ch_getter(int ch, uint8_t* test_shadow,
                                         uint16_t pc, uint16_t testseg,
                                         uint16_t* out_val, uint16_t* out_pc) {
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    vm.es = v2_m2c_base ? v2_m2c_base + (uint32_t)testseg * 16 : test_shadow;
    vm.cs_base = v2_m2c_base ? v2_m2c_base + 0x1A20 : nullptr;
    vm.obj = 6; vm.pc = pc; vm.running = true; vm.carry = false; vm.slot = 3;
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    uint16_t v = 0;
    switch (ch) {
    case 0: v = v2_vm_read_literal(vm); break;
    case 1: v = v2_vm_read_indexed_field(vm); break;
    case 2: v = v2_vm_read_indirect(vm); break;
    case 3: v = v2_vm_read_indexed_field_1995(vm); break;
    }
    if (out_val) *out_val = v;
    if (out_pc) *out_pc = vm.pc;
    v2_vm_acc_base = saved_acc;
}
uint16_t v2_fntest_call_rng_12312(uint8_t* test_shadow) {
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow; vm.es = test_shadow;
    vm.cs_base = v2_m2c_base ? v2_m2c_base + 0x1A20 : nullptr;
    vm.obj = 6; vm.pc = 0; vm.running = true; vm.slot = 3;
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    uint16_t v = v2_vm_read_random(vm);
    v2_vm_acc_base = saved_acc;
    return v;
}

// Helper: compute indexed+1995 write target address.
// Pattern A: idx byte → di = ds:[idx-0x6CBA]; si = ds:0x42; di += ds:[si+0x1995]; target = di + 0x14E5
// Used by 0x5B (ADD), 0x5E (SUB), 0x64 (OR), 0x67 (AND) indexed+1995 variants.
uint16_t v2_vm_indexed_1995_target(V2VM& vm) {
    uint16_t idx = vm.read_u8();
    uint16_t di = *(uint16_t*)(vm.shadow +(uint16_t)(idx - LUT_FIELD_OFF));
    uint16_t si = vm.global_r(DS_CUR_OBJ);
    di += ObjRef{vm, si}.u16(OBJ_PARTNER);
    vm.si_track = si;               // orig: MOV si,ds:42h
    vm.di_track = di;               // orig: slot address left in DI (task #15)
    return (uint16_t)(di + OBJ_FIELD_BASE);
}

// Helper: compute indexed field B target address (ds:0x42-relative).
// Pattern B: idx byte → si = ds:[idx-0x6CBA]; si += ds:0x42; target = si + 0x14E5
// Used by 0x90, 0x93 conditional ADD/SUB variants.
uint16_t v2_vm_indexed_field_b_target(V2VM& vm) {
    uint16_t idx = vm.read_u8();
    uint16_t si = *(uint16_t*)(vm.shadow +(uint16_t)(idx - LUT_FIELD_OFF));
    si += vm.global_r(DS_CUR_OBJ);
    return (uint16_t)(si + OBJ_BBOX_Y0);
}

// sub_153ea / sub_15403 / sub_1542a / sub_15445 — bit-test core family.
// Each reads a mask byte (LUT word at [idx1-0x6C34]) plus one operand and
// returns AX = (operand & mask) ? 1 : 0 (the JZ path keeps the AND's zero).
// The ds:0x8A accumulator write belongs to the CALLERS (sub_14b4b/59/60).
uint16_t v2_vm_bittest_153ea(V2VM& vm) {           // literal word, bx+=3
    uint8_t idx1 = vm.read_u8();
    uint16_t val = vm.read_u16();
    vm.si_track = idx1;             // orig tail: POP si → the mask byte
    uint16_t mask = *(uint16_t*)(vm.shadow +(uint16_t)(idx1 - LUT_BIT_MASK));
    return (val & mask) ? 1 : 0;
}
uint16_t v2_vm_bittest_15403(V2VM& vm) {           // self field, bx+=2
    uint8_t idx1 = vm.read_u8();
    uint8_t idx2 = vm.read_u8();
    uint16_t field_off = *(uint16_t*)(vm.shadow +(uint16_t)(idx2 - LUT_FIELD_OFF));
    uint16_t si = (uint16_t)(field_off + vm.global_r(DS_CUR_OBJ));
    uint16_t val = *(uint16_t*)(vm.shadow +(uint16_t)(si + OBJ_BBOX_Y0));
    vm.si_track = idx1;             // orig tail: POP si → the mask byte
    uint16_t mask = *(uint16_t*)(vm.shadow +(uint16_t)(idx1 - LUT_BIT_MASK));
    return (val & mask) ? 1 : 0;
}
uint16_t v2_vm_bittest_1542a(V2VM& vm) {           // ds:[addr], bx+=3
    uint8_t idx1 = vm.read_u8();
    uint16_t addr = vm.read_u16();
    uint16_t val = vm.ds_read(addr);
    vm.si_track = idx1;             // orig tail: POP si → the mask byte
    uint16_t mask = *(uint16_t*)(vm.shadow +(uint16_t)(idx1 - LUT_BIT_MASK));
    return (val & mask) ? 1 : 0;
}
uint16_t v2_vm_bittest_15445(V2VM& vm) {           // partner field, bx+=2
    uint8_t idx1 = vm.read_u8();
    uint8_t idx2 = vm.read_u8();
    uint16_t di = *(uint16_t*)(vm.shadow +(uint16_t)(idx2 - LUT_FIELD_OFF));
    uint16_t obj = vm.global_r(DS_CUR_OBJ);
    di = (uint16_t)(di + *(uint16_t*)(vm.shadow + (uint16_t)(obj + OBJ_PARTNER)));
    vm.di_track = di;               // orig leaves the field address in DI
    uint16_t val = *(uint16_t*)(vm.shadow +(uint16_t)(di + OBJ_BBOX_Y0));
    vm.si_track = idx1;             // orig 15445 tail: POP si → first byte
    uint16_t mask = *(uint16_t*)(vm.shadow +(uint16_t)(idx1 - LUT_BIT_MASK));
    return (val & mask) ? 1 : 0;
}

// ============================================================================
// Value-reading helpers (replicate sub_1547e, sub_15485, sub_1549a)
// ============================================================================

// sub_1547e: read literal 16-bit value from bytecode (consumes 2 bytes)
uint16_t v2_vm_read_literal(V2VM& vm) {
    return vm.read_u16();
}

// sub_15485: read 1-byte index → table lookup → add obj → read field (consumes 1 byte)
// Original:
//   si = es:[bx] & 0xFF; bx++
//   si = ds:[(uint16_t)(si - 0x6CBA)]   ← table lookup (outside shadow range, use real DS)
//   si += ds:0x42                         ← add current object
//   ax = ds:[si + 0x14E5]                 ← read field value (in shadow range)
uint16_t v2_vm_read_indexed_field(V2VM& vm) {
    uint16_t idx = vm.read_u8();
    uint16_t lookup_addr = (uint16_t)(idx - LUT_FIELD_OFF); // 16-bit wrap — outside shadow range
    uint16_t si = *(uint16_t*)(vm.shadow +lookup_addr);
    si += vm.global_r(DS_CUR_OBJ);
    vm.si_track = si;               // orig ch1 leaves the field address in SI
    return vm.ds_read((uint16_t)(si + OBJ_FIELD_BASE));
}

// sub_1549a: read 16-bit address from bytecode, dereference (consumes 2 bytes)
uint16_t v2_vm_read_indirect(V2VM& vm) {
    uint16_t addr = vm.read_u16();
    vm.si_track = addr;             // orig ch2: MOV si,es:[bx] — address in SI
    return vm.ds_read(addr);
}

// sub_154a3: indexed field + 0x1995, consumes 1 byte
// Original: si = es:[bx] & 0xFF; bx++; di = ds:[si-0x6CBA]; si = ds:0x42;
//           di += ds:[si+0x1995]; ax = ds:[di+0x14E5]
uint16_t v2_vm_read_indexed_field_1995(V2VM& vm) {
    uint16_t idx = vm.read_u8();
    uint16_t di = *(uint16_t*)(vm.shadow +(uint16_t)(idx - LUT_FIELD_OFF));
    uint16_t si = vm.global_r(DS_CUR_OBJ);
    di += ObjRef{vm, si}.u16(OBJ_PARTNER);
    vm.si_track = si;               // orig ch3: MOV si,ds:42h stays in SI
    vm.di_track = di;               // orig leaves the field address in DI
    return ObjRef{vm, di}.u16(OBJ_FIELD_BASE);
}

// sub_12312: pseudo-random number generator, consumes 0 bytes
// Original: if word_288AC != 0 → return word_288AC
// else: EAX = dword_30B19 * 0x15A4E35 + 1; store; return (AX >> 8) & 0x7FFF
// sub_12312: exact replica using shadow DS for state.
// dword_30B19 (LCG seed) at DS:0x8639, word_288AC at DS:0x03CC, word_28832 at DS:0x0352.
uint16_t v2_vm_read_random(V2VM& vm) {
    uint16_t mode_flag = vm.ds_read(DS_GAME_MODE_AC); // word_288AC
    if (mode_flag != 0) {
        // Path 2: LFSR — xchg ah,al; word_28832 = ax; RCL ax,3; word_28832 ^= ax
        uint16_t val = vm.ds_read(DS_RNG_TIMER);    // word_28832
        val = (uint16_t)((val >> 8) | (val << 8)); // xchg ah, al
        vm.ds_write(DS_RNG_TIMER, val);
        // RCL ax, 3: 17-bit rotate left (CF=0 from VM dispatch SHL).
        // {CF, ax} = 17 bits. CF=0 at entry (SHL si,1 in dispatch clears CF for opcode < 128).
        uint32_t val17 = (uint32_t)val; // CF=0 → bit 16 = 0
        val17 = ((val17 << 3) | (val17 >> 14)) & 0x1FFFF;
        uint16_t rotated = (uint16_t)(val17 & 0xFFFF);
        vm.ds_write(DS_RNG_TIMER, vm.ds_read(DS_RNG_TIMER) ^ rotated); // XOR [mem], ax — modifies memory
        return rotated; // Original returns ax (the rotated value), NOT the XOR'd memory
    }
    // Path 1: LCG — eax = eax * 0x15A4E35 + 1; return ROR(eax, 16)
    uint32_t seed = (uint32_t)v2gs(vm.shadow).rng_seed_lo() | ((uint32_t)v2gs(vm.shadow).startup_cx() /* LCG hi overlays the startup probe word @863B */ << 16); // dword_30B19
    // MUL edx (0x2324) clobbers EDX = high32(seed*0x15A4E35) — №40 model,
    // consumed by opcode bodies that carry a value in DX across this fetch.
    vm.ch4_mul_dx = (uint16_t)(((uint64_t)seed * 0x15A4E35ull) >> 32);
    vm.ch4_mul_clobber = true;
    seed = seed * 0x15A4E35 + 1;
    { v2gs(vm.shadow).rng_seed_lo((uint16_t)seed); v2gs(vm.shadow).startup_cx((uint16_t)(seed >> 16)); }
    v2_gs_evac_mirror_span(vm.shadow, DS_RNG_SEED, 4);  // stage-4 bridge: hi word overlays startup_cx
    uint32_t rot = (seed >> 16) | (seed << 16); // ROR eax, 16
    return (uint16_t)rot;
}

// ============================================================================
// off_30C98 unified dispatcher (sub_15473 / sub_15470)
// Reads a value from bytecode using one of 5 methods based on (mode & 7).
// sub_15473: dispatch on (ax & 7)
// sub_15470: SHR ax,3 then dispatch on (ax & 7) — used for second value
// ============================================================================

// site_ret_ip: the word channels 6/7 POP at THIS `CALL sub_15473/sub_15470`
// site. NOTE: the m2c port's CALL_ pushes the eip OF THE CALL INSTRUCTION
// ITSELF (real 8086 would push call+3) — the verify baseline is the port, so
// these constants are the CALL eips (empirically confirmed by the vmops
// channel cases: orig writes 0x4F65, not 0x4F68). out_interrupt: set true
// when the orig handler RETNs THROUGH the caller frame (channels 6/7):
//   depth-1 sites (opcode → CALL dispatch): the opcode handler must return to
//   the VM loop immediately, executing nothing past the dispatch;
//   depth-2 sites (opcode → wrapper → CALL dispatch): the WRAPPER cuts its
//   tail; the opcode continues after the wrapper call (orig lands there), the
//   "value" it sees in AX is the POP'd site_ret_ip.
// For the JMP-tail site (sub_12543) the word on the stack belongs to the
// wrapper's own caller — pass THAT call site's eip instead.
uint16_t v2_vm_dispatch_30C98(V2VM& vm, uint8_t mode,
                                     uint16_t site_ret_ip, bool* out_interrupt) {
    v2_ch30c98_count[mode & 7]++;
    vm.ch4_mul_clobber = false;   // №40: flag describes THIS dispatch only
    switch (mode & 7) {
    case 0: return v2_vm_read_literal(vm);           // sub_1547e: 2 bytes
    case 1: return v2_vm_read_indexed_field(vm);     // sub_15485: 1 byte
    case 2: return v2_vm_read_indirect(vm);          // sub_1549a: 2 bytes
    case 3: return v2_vm_read_indexed_field_1995(vm);// sub_154a3: 1 byte
    case 4: return v2_vm_read_random(vm);            // sub_12312: 0 bytes
    // Channels 5-7: the off_30C98[si] word read overruns into off_30CA2
    // (table overlap) — the "getter" jumps into the SETTER handlers.
    case 5:
        // locret_15504: plain RETN — a clean no-op getter. AX still holds the
        // dispatch prologue's (mode&7)<<1 = 0x000A; bx untouched.
        return 0x000A;
    case 6: {
        // loc_154cb entered as a getter: MOV si,es:[bx]; INC bx; AND si,0xFF;
        // MOV si,[si-6CBA]; ADD si,ds:42; POP ax  ← eats THIS site's return
        // word (there was no matching PUSH); MOV [si+14E5],ax; RETN → returns
        // through the caller frame.
        uint16_t idx = vm.read_u8();
        uint16_t si = *(uint16_t*)(vm.shadow + (uint16_t)(idx - LUT_FIELD_OFF));
        si = (uint16_t)(si + vm.global_r(DS_CUR_OBJ));
        vm.ds_write((uint16_t)(si + OBJ_BBOX_Y0), site_ret_ip);
        vm.si_track = si;     // escape getter leaves the store address in SI
        if (out_interrupt) *out_interrupt = true;
        return site_ret_ip;   // AX after the POP
    }
    default: {
        // loc_154e1 as a getter: MOV si,es:[bx]; ADD bx,2 (word address, no
        // 0xFF mask); POP ax (site return word); MOV [si],ax; RETN through.
        uint16_t addr = vm.read_u16();
        vm.ds_write(addr, site_ret_ip);
        vm.si_track = addr;   // escape getter leaves the store address in SI
        if (out_interrupt) *out_interrupt = true;
        return site_ret_ip;
    }
    }
}

// ============================================================================
// Branch operations (replicate sub_142cf and sub_142c1)
// ============================================================================

// sub_142cf: simple jump — pc = es:[pc]
void v2_vm_do_jump(V2VM& vm) {
    if (vm.pc >= 0xC000) { static int _h=0; _h++; if(_h<=5) fprintf(stderr,"V2-ES-JUMP: pc=%04X obj=%d\n",vm.pc,vm.obj); }
    vm.pc = *(uint16_t*)(vm.es + vm.pc);
}

// sub_142c1: ADD bx,2; si=ds:0x42; [si+0x137D]=bx; SUB bx,2; bx=es:[bx]
void v2_vm_do_call_jump(V2VM& vm) {
    uint16_t si = vm.global_r(DS_CUR_OBJ);
    ObjRef{vm, si}.w16(OBJ_ALT_PC, vm.pc + 2);  // save alt_pc to shadow DS
    vm.pc = *(uint16_t*)(vm.es + vm.pc);   // jump
}

// sub_15403 helper: reads 2 bytes (two INC bx), pattern B (ds:0x42, NO 0x1995).
// idx1=mask index, idx2=field index. val = ds:[ds:[idx2-0x6CBA] + ds:0x42 + 0x14E5] & ds:[idx1-0x6C34].
uint16_t v2_vm_read_indexed_field_15403(V2VM& vm) {
    return v2_vm_bittest_15403(vm);
}

// sub_15445 helper: reads 2 bytes (two INC bx), indexed + 0x1995
uint16_t v2_vm_read_indexed_field_15445(V2VM& vm) {
    return v2_vm_bittest_15445(vm);
}

// ============================================================================
// sub_154bf dispatch (off_30CA2 table, 5 entries)
// Called by opcodes 0x16, 0x14 and others for position/field writes.
// ax = value to write, si (pushed) = dispatch index.
// off_30CA2 entries:
//   [0] locret_15504: RETN (no-op, 0 bytes)
//   [1] loc_154cb: indexed field write → [si+0x14E5], 1 byte consumed
//   [2] loc_154e1: direct addr write → [addr], 2 bytes consumed
//   [3] loc_154eb: indexed field+0x1995 write → [di+0x14E5], 1 byte consumed
//   [4] locret_15504: RETN (no-op, 0 bytes)
// ============================================================================
void v2_vm_setter_154bf(V2VM& vm, uint16_t ax_val, uint8_t mode) {
    // sub_154bf: PUSH si (the VALUE), AND ax,7, SHL 1, JMP off_30CA2[mode & 7]
    uint8_t entry = mode & 7;

    switch (entry) {
    case 0: // locret_15504 as a SETTER: plain RETN with the pushed VALUE on
    case 4: // top of the stack — POP ip = value → jump onto a DATA word.
        // (Channels 1-3 POP the value into ax first; 0/4 never do.)
        v2_vm_ch67_ub_guard(vm, "setter ch0/4 @locret_15504: RETN onto the pushed value");
        break;

    case 1: { // loc_154cb: indexed field write, 1 byte
        // MOV si, es:[bx]; INC bx; AND si,0xFF; MOV si,[si-0x6CBA]; ADD si,ds:0x42
        // POP ax; MOV [si+0x14E5], ax
        uint8_t idx = vm.read_u8();
        uint16_t field_off = *(uint16_t*)(vm.shadow +(uint16_t)(idx - LUT_FIELD_OFF));
        uint16_t target = field_off + vm.global_r(DS_CUR_OBJ);
        vm.si_track = target;          // orig leaves the slot base in SI
        ObjRef{vm, target}.w16(OBJ_BBOX_Y0, ax_val);
        break;
    }

    case 2: { // loc_154e1: direct addr write, 2 bytes
        // MOV si, es:[bx]; ADD bx,2; POP ax; MOV [si], ax
        uint16_t addr = vm.read_u16();
        vm.si_track = addr;            // orig leaves the address in SI
        vm.ds_write(addr, ax_val);
        break;
    }

    case 3: { // loc_154eb: indexed field + 0x1995 write, 1 byte
        // MOV si, es:[bx]; INC bx; AND si,0xFF; MOV di,[si-0x6CBA];
        // MOV si,ds:0x42; ADD di,[si+0x1995]; POP ax; MOV [di+0x14E5], ax
        uint8_t idx = vm.read_u8();
        uint16_t field_off = *(uint16_t*)(vm.shadow +(uint16_t)(idx - LUT_FIELD_OFF));
        uint16_t si_obj = vm.global_r(DS_CUR_OBJ);
        uint16_t di_addr = field_off + ObjRef{vm, si_obj}.u16(OBJ_PARTNER);
        vm.si_track = si_obj;          // orig: MOV si,ds:42h
        vm.di_track = di_addr;         // orig: field address left in DI
        ObjRef{vm, di_addr}.w16(OBJ_BBOX_Y0, ax_val);
        break;
    }

    // Channels 5-7: the off_30CA2[si] word read overruns into off_30CAC (the
    // main-opcode dispatch table) — the "setter" jumps into unrelated handlers.
    case 5: {
        // sub_142b7 (= main-opcode 0x00 handler): POP ax (eats the value),
        // then [ds:0x42 obj + 0x132D] = BX — stores the CURRENT anim PC into
        // the object's script-resume slot. Normal RETN afterwards (the pop
        // rebalanced the frame) — a fully deterministic, clean channel.
        uint16_t si_obj = vm.global_r(DS_CUR_OBJ);
        vm.si_track = si_obj;          // orig sub_142b7: MOV si,ds:42h
        ObjRef{vm, si_obj}.w16(OBJ_PC, vm.pc);
        (void)ax_val;   // the popped value is discarded by the orig too
        break;
    }
    case 6:
        // nullsub_5: immediate RETN → POP ip = the pushed VALUE → jump onto
        // a data word. Non-representable control flow.
        v2_vm_ch67_ub_guard(vm, "setter ch6 @nullsub_5: RETN onto the pushed value");
        break;
    default: {
        // sub_177b2 (the sound-play handler): seq = es:[bx] (ADD bx,2) & 0xFF,
        // falls into sub_177bb → real SFX side effects (0x304 mute gate inside,
        // audit + DS slot bookkeeping), THEN its final RETN pops the pushed
        // VALUE → data jump. Model the deterministic prefix exactly, then guard.
        uint16_t seq = vm.read_u16() & 0xFF;
        uint16_t cur_obj = vm.global_r(DS_CUR_OBJ);
        if (vm.ds_read(DS_SFX_MUTE) == 0)
            fx::play_sfx(vm.shadow, seq, cur_obj);
        v2_vm_ch67_ub_guard(vm, "setter ch7 @sub_177b2: RETN onto the pushed value after SFX");
        break;
    }
    }
}

// 0x39 (sub_145da): skip 3 bytes. Reads byte (discarded) + word (into ax, NOT acc).
// ax return value not used by VM loop. Pure 3-byte skip.
static void v2_vm_op_39(V2VM& vm) {
    vm.read_u8();  // byte (discarded)
    vm.read_u16(); // word (into ax, NOT ds:0x8A)
}

// ============================================================================
// Unimplemented opcode handler
// ============================================================================
static void v2_vm_op_unimpl(V2VM& vm) {
    // Skip unknown opcodes — log once per opcode
    static bool logged[256] = {};
    uint8_t op = vm.es[vm.pc - 1]; // pc already advanced past opcode
    if (!logged[op]) {
        printf("V2-VM: unimplemented opcode 0x%02X at pc=0x%04X obj=%d\n", op, vm.pc - 1, vm.obj);
        logged[op] = true;
    }
    // Most opcodes read parameters — we don't know how many bytes to skip.
    // Stop execution to avoid desync.
    vm.running = false;
}

// ============================================================================
// Initialize opcode table
// ============================================================================

void v2_vm_init_table() {
    if (v2_vm_table_initialized) return;

    // Default: all unimplemented
    for (int i = 0; i < 256; i++)
        v2_vm_optable[i] = v2_vm_op_unimpl;

    // Control flow
    v2_vm_optable[0x00] = v2_vm_op_yield;
    v2_vm_optable[0x01] = v2_vm_op_nop;
    v2_vm_optable[0x03] = v2_vm_op_jump;
    v2_vm_optable[0x04] = v2_vm_op_sound1;
    v2_vm_optable[0x05] = v2_vm_op_save_alt_pc;
    v2_vm_optable[0x06] = v2_vm_op_load_alt_pc;
    v2_vm_optable[0x0C] = v2_vm_op_0C;  // vertical flip — full logic
    v2_vm_optable[0x0D] = v2_vm_op_0D;  // clear bit — full logic
    v2_vm_optable[0x0E] = v2_vm_op_0E;  // set bit — full logic
    v2_vm_optable[0x0F] = v2_vm_op_exit_with_flag; // exit VM + flag

    v2_vm_optable[0x08] = v2_vm_op_08;  // horizontal flip
    v2_vm_optable[0x12] = v2_vm_op_12;  // release animation
    v2_vm_optable[0x14] = v2_vm_op_14;  // object search/creation
    v2_vm_optable[0x1E] = v2_vm_op_1E;  // sub_1444f: anim load + off_30C8E[0] (sub_158c8 variant)
    v2_vm_optable[0x1F] = v2_vm_op_1F;  // anim load + off_30C8E[0] (sub_158d7 variant)
    v2_vm_optable[0x23] = v2_vm_op_23;  // anim load + off_30C8E[2] (sub_158d7)
    v2_vm_optable[0x31] = v2_vm_op_31;  // sub_144d3: sub_158e6 flip-point search + off_30C8E[2]
    v2_vm_optable[0x35] = v2_vm_op_35;  // sub_15e91: collision search ALL objects, 3+1 bytes
    v2_vm_optable[0x36] = v2_vm_op_36;  // sub_15e8a: search objects + conditional jump
    v2_vm_optable[0x37] = v2_vm_op_37;  // collision check sub_155d6
    v2_vm_optable[0x41] = v2_vm_op_41;   // sub_1242e: text display, full bytecode consumption
    v2_vm_optable[0x45] = v2_vm_op_45;   // sub_12634: text display variant (sub_1250b + sub_125fa)
    v2_vm_optable[0x87] = v2_vm_op_87;   // sub_14abb: indexed field, ne→skip eq→call-jump
    v2_vm_optable[0x42] = v2_vm_op_42;  // cmd buffer type 2
    v2_vm_optable[0x5D] = v2_vm_op_5D;  // subtract acc from addr
    v2_vm_optable[0x7C] = v2_vm_op_7C;  // signed comparison >= (literal, jump)
    v2_vm_optable[0x81] = v2_vm_op_81;  // signed >= literal: acc>=val → skip, acc<val → jump (opposite of 0x7C)
    v2_vm_optable[0x82] = v2_vm_op_82;  // signed >= indexed, jump
    v2_vm_optable[0x22] = v2_vm_op_22;   // sub_14453: anim load (sub_158c8) + off_30C8E[2]
    v2_vm_optable[0x48] = v2_vm_op_48;   // sub_14fec: position delta from dispatched coords, 1B+dispatch
    v2_vm_optable[0x49] = v2_vm_op_49;   // sub_14fc4: X/Y dispatch + anim load + off_30C8E[0]
    v2_vm_optable[0x4A] = v2_vm_op_4A;   // sub_14fc8: same as 0x49 but off_30C8E[2]
    // 0x4E = sub_144fd: PUSH 0 + sub_163ac (0 bytes) + off_30C8E[0]
    // off_30C8E[0] = loc_144e9: no carry → skip 2, carry → jump
    // sub_163ac sets carry based on position check (not animation load)
    // Dispatch off_30C8E[0] with carry state from sub_163ac tile check
    v2_vm_optable[0x4E] = v2_vm_op_4E;  // sub_144fd: sub_163ac (tile check) + off_30C8E[0]
    v2_vm_optable[0x7E] = v2_vm_op_7E;   // sub_1494b: signed >= indirect, jump
    v2_vm_optable[0x83] = v2_vm_op_83;   // sub_149c3: signed < indirect, jump
    v2_vm_optable[0x91] = v2_vm_op_91;   // sub_146f6: hflip → add/sub acc to addr, 2 bytes
    v2_vm_optable[0x98] = v2_vm_op_98;   // sub_14b52: load acc from indexed+1995 bit test, 2 bytes
    v2_vm_optable[0x6A] = v2_vm_op_6A;   // sub_1488b: unsigned >= indirect, jump
    v2_vm_optable[0x6B] = v2_vm_op_6B;   // sub_1489d: unsigned >= indexed+1995, jump
    v2_vm_optable[0x6C] = v2_vm_op_6C;   // sub_148af: unsigned >= random, jump
    v2_vm_optable[0x6F] = v2_vm_op_6F;   // sub_148e5: unsigned < indirect, jump
    v2_vm_optable[0x71] = v2_vm_op_71;   // sub_14909: unsigned < random, jump
    v2_vm_optable[0x76] = v2_vm_op_76;   // sub_14a4b: eq random, jump
    v2_vm_optable[0x7B] = v2_vm_op_7B;   // sub_14a9b: ne random, jump
    v2_vm_optable[0x94] = v2_vm_op_94;   // sub_14763: hflip → sub/add acc to addr (opposite of 0x91)
    v2_vm_optable[0xA8] = v2_vm_op_A8;   // sub_14d91: sub_153ea bit test, ne→skip eq→jump
    v2_vm_optable[0xAD] = v2_vm_op_AD;   // sub_14de4: sub_153ea bit test, eq→skip ne→jump
    v2_vm_optable[0xB3] = v2_vm_op_B3;   // sub_14e47: sub_15403 bit test, ne→skip eq→call-jump
    v2_vm_optable[0x07] = v2_vm_op_07;   // sub_1368c: hflip if NOT flipped (opposite of 0x08)
    v2_vm_optable[0x09] = v2_vm_op_09;  // sub_13743: vflip if flag 0x80 NOT set, 0 bytes
    v2_vm_optable[0x0A] = v2_vm_op_0A;  // sub_13733: vflip if flag 0x80 set, 0 bytes
    v2_vm_optable[0x0B] = v2_vm_op_0B;  // sub_1369c: unconditional hflip
    v2_vm_optable[0x11] = v2_vm_op_11;  // sub_14334: sub_15505(self, linked), 0 bytes
    v2_vm_optable[0x15] = v2_vm_op_15;  // sub_150fc: relative pos to viking → 2x sub_154bf, 1 byte
    v2_vm_optable[0x1B] = v2_vm_op_1B;  // sub_143fe: obj0 collision + 2 vel bytes, 2 bytes
    v2_vm_optable[0x24] = v2_vm_op_24;  // sub_144ad: flip-aware anim load + off_30C8E[2], 1 byte
    v2_vm_optable[0x3A] = v2_vm_op_3A;  // sub_14340: sub_15505(linked, self), 0 bytes
    v2_vm_optable[0x47] = v2_vm_op_nop;  // nullsub_4: NOP, 0 bytes
    v2_vm_optable[0x17] = v2_vm_op_17;  // sub_143f2: set 141D=0 + read 2 velocity bytes
    v2_vm_optable[0x3E] = v2_vm_op_3E;  // sub_14590: clear palette, 0 bytes
    v2_vm_optable[0x26] = v2_vm_op_26;   // sub_14edd: 2 mode bytes + 4 dispatches
    v2_vm_optable[0x63] = v2_vm_op_63;   // sub_147ff: OR acc with ds:[addr], 2 bytes
    v2_vm_optable[0x7D] = v2_vm_op_7D;   // sub_14933: signed >= indexed, jump, 1 byte
    v2_vm_optable[0x9D] = v2_vm_op_9D;   // sub_14ba7: conditional mask load, 1 byte
    v2_vm_optable[0x9E] = v2_vm_op_9E;   // sub_14bcf: conditional mask load, 1 byte
    v2_vm_optable[0xB5] = v2_vm_op_B5;   // sub_14e67: indexed+1995 bit test, ne→skip eq→call-jump
    v2_vm_optable[0x27] = v2_vm_op_27;   // sub_14f09: tile lookup + position write, 2 mode bytes
    v2_vm_optable[0x5F] = v2_vm_op_5F;   // sub_147a7: AND acc with indexed field, 1 byte
    v2_vm_optable[0x61] = v2_vm_op_61;   // sub_147cb: AND acc with indexed+1995 field, 1 byte
    v2_vm_optable[0x65] = v2_vm_op_65;   // sub_14827: XOR acc with indexed field, 1 byte
    v2_vm_optable[0xA3] = v2_vm_op_A3;   // sub_14d3d: conditional OR mask to DS address, 3 bytes
    v2_vm_optable[0xAA] = v2_vm_op_AA;   // sub_14da1: indexed+1995 bit test, ne→skip eq→jump
    v2_vm_optable[0xAF] = v2_vm_op_AF;   // sub_14e04: sub_1542a bit test, eq→skip ne→jump
    v2_vm_optable[0x30] = v2_vm_op_30;   // sub_144cf: sub_158e6 flip search + off_30C8E[0], 3 bytes
    v2_vm_optable[0x39] = v2_vm_op_39;   // sub_145da: skip 3 bytes (byte+word, not stored)
    v2_vm_optable[0x4F] = v2_vm_op_4F;   // sub_14501: sub_163ac tile check + off_30C8E[2], 2 bytes
    v2_vm_optable[0xB6] = v2_vm_op_B6;   // sub_14e77: sub_12312 PRNG + conditional call, 2 bytes
    v2_vm_optable[0xB8] = v2_vm_op_B8;   // sub_14e9a: sub_15403 indexed bit test + conditional call, 4 bytes
    v2_vm_optable[0x59] = v2_vm_op_59;   // sub_146de: add acc to indexed field, 1 byte
    v2_vm_optable[0xAE] = v2_vm_op_AE;   // sub_14df4: indexed+1995 bit test, eq→skip ne→jump
    v2_vm_optable[0xC2] = v2_vm_op_C2;   // sub_151b8: player-search + off_30C8E[0], 1 byte
    v2_vm_optable[0xCB] = v2_vm_op_43;  // sub_1267b: same as 0x43
    v2_vm_optable[0xCF] = v2_vm_op_CF;   // sub_152c6: viewport bounds check, within→skip outside→jump
    v2_vm_optable[0xD2] = v2_vm_op_D2;  // password system
    v2_vm_optable[0xD3] = v2_vm_op_D3;  // sub_12829: password verify, 0 bytes, full logic

    // Sound
    v2_vm_optable[0x02] = v2_vm_op_sound;

    // State operations
    v2_vm_optable[0x19] = v2_vm_op_19;
    v2_vm_optable[0x2E] = v2_vm_op_2E;  // sub_1522c: collision search params, 2 bytes
    v2_vm_optable[0x2F] = v2_vm_op_2F;
    v2_vm_optable[0x46] = v2_vm_op_46;
    v2_vm_optable[0x97] = v2_vm_op_bit_test;  // sub_14b4b→sub_153ea: bytecode literal bit test

    // Load accumulator (exact)
    v2_vm_optable[0x51] = v2_vm_op_load_acc_literal;   // sub_14624
    v2_vm_optable[0x52] = v2_vm_op_load_acc_indexed;  // sub_1462e
    v2_vm_optable[0x53] = v2_vm_op_load_acc_indirect;  // sub_14646

    // Accumulator-based conditional branches (exact condition evaluation)
    v2_vm_optable[0x72] = v2_vm_op_72;  // sub_14a0b: literal eq→skip ne→jump
    v2_vm_optable[0x73] = v2_vm_op_73;  // sub_14a1b: indexed eq→skip ne→jump
    v2_vm_optable[0x74] = v2_vm_op_74;  // sub_14a2b: indirect eq→skip ne→jump
    v2_vm_optable[0x77] = v2_vm_op_77;  // sub_14a5b: literal ne→skip eq→jump
    v2_vm_optable[0x78] = v2_vm_op_78;  // sub_14a6b: indexed ne→skip eq→jump
    v2_vm_optable[0x89] = v2_vm_op_89;   // ne→skip eq→call-jump indexed+1995
    v2_vm_optable[0x8A] = v2_vm_op_8A;   // ne→skip eq→call-jump random
    v2_vm_optable[0x8B] = v2_vm_op_8B;  // sub_14afb: literal eq→skip ne→call-jump
    v2_vm_optable[0x8C] = v2_vm_op_8C;  // sub_14b0b: indexed eq→skip ne→call-jump
    v2_vm_optable[0x8D] = v2_vm_op_8D;   // eq→skip ne→call-jump indirect
    v2_vm_optable[0x8E] = v2_vm_op_8E;   // eq→skip ne→call-jump indexed+1995
    v2_vm_optable[0x8F] = v2_vm_op_8F;   // eq→skip ne→call-jump random

    // Collision conditionals (verified implementations)
    v2_vm_optable[0x1A] = v2_vm_op_1A;  // sub_155d6 (1B) + skip/call-jump
    v2_vm_optable[0x1D] = v2_vm_op_1D;  // sub_156c0 (2B) + skip/call-jump
    v2_vm_optable[0x38] = v2_vm_op_38;  // sub_156c0 (2B) + skip/call-jump

    // Collision with 1-byte read (like sub_155d6/sub_15788 pattern)
    v2_vm_optable[0x32] = v2_vm_op_32;   // sub_15788 (1B) + skip/call-jump
    v2_vm_optable[0x33] = v2_vm_op_33;   // sub_157eb (1B) + skip/call-jump

    // Destroy object + exit VM
    v2_vm_optable[0x10] = v2_vm_op_10;   // sub_14327: full sub_13c93 logic
    // Conditional on animation state
    v2_vm_optable[0x1C] = v2_vm_op_1C;   // sub_1443d: [obj+0x1A35] != 0 ? skip : jump
    // Animation load variants — all consume 1 byte + off_30C8E dispatch
    v2_vm_optable[0x20] = v2_vm_op_20;   // sub_144a9: anim load + off_30C8E[0] (flip-aware sub_158aa/158b9)
    v2_vm_optable[0x21] = v2_vm_op_21;   // sub_14483: anim load + off_30C8E[0]
    v2_vm_optable[0x13] = v2_vm_op_13;  // sub_1434c: level/palette cmd, 3 bytes, full logic
    v2_vm_optable[0x3D] = v2_vm_op_3D;   // sub_14532: palette set, 3 bytes
    v2_vm_optable[0x34] = v2_vm_op_34;   // sub_150b5: find nearest player + position delta
    v2_vm_optable[0x3F] = v2_vm_op_3F;   // sub_145e5: OR 0x4000 on all sub-sprites
    v2_vm_optable[0x40] = v2_vm_op_40;   // sub_14604: AND 0x9FFF on all sub-sprites
    // Subtract accumulator from indexed field
    v2_vm_optable[0x5C] = v2_vm_op_5C;   // sub_1474b: field -= acc, 1 byte
    // Collision check via sub_1584e
    v2_vm_optable[0x3C] = v2_vm_op_3C;   // sub_15838: sub_1584e + ds:0x38E += 2
    // Bit test + call-jump
    v2_vm_optable[0xB2] = v2_vm_op_B2;   // sub_14e37: sub_153ea (3B) + cmp acc

    // 0 bytes consumed — state modifications only
    v2_vm_optable[0x16] = v2_vm_op_16;    // sub_15106: position delta + dual sub_154bf dispatch
    v2_vm_optable[0x43] = v2_vm_op_43;   // sub_1267b: cmd buffer write type=4, 0 bytes
    v2_vm_optable[0x4B] = v2_vm_op_4B;    // OR 0x2000 flag — full logic
    v2_vm_optable[0x9B] = v2_vm_op_9B;   // sub_14b67: acc = random & 1, 0 bytes
    v2_vm_optable[0x9C] = v2_vm_op_9C;   // cond acc load + AND/OR field — full logic
    v2_vm_optable[0x9F] = v2_vm_op_9F;   // sub_14c09: cond_mask + AND indexed, 2 bytes
    v2_vm_optable[0xA0] = v2_vm_op_A0;   // sub_14c37: cond_mask + AND direct addr, 3 bytes
    v2_vm_optable[0xA1] = v2_vm_op_A1;   // sub_14c59: cond_mask + ADD indexed+1995, 2 bytes
    v2_vm_optable[0xA2] = v2_vm_op_A2;   // sub_14d0f: cond_mask + OR indexed, 2 bytes
    v2_vm_optable[0xA4] = v2_vm_op_A4;   // sub_14d5f: cond_mask + OR indexed+1995, 2 bytes
    v2_vm_optable[0xA5] = v2_vm_op_A5;   // sub_14c8d: cond_mask + XOR indexed, 2 bytes
    v2_vm_optable[0xA6] = v2_vm_op_A6;   // sub_14cbb: cond_mask + XOR direct addr, 3 bytes
    v2_vm_optable[0xA7] = v2_vm_op_A7;   // sub_14cdd: cond_mask + XOR indexed+1995, 2 bytes
    v2_vm_optable[0xAC] = v2_vm_op_AC;   // sub_14dd1: random&1 eq→jump, 0+2 bytes
    v2_vm_optable[0xB1] = v2_vm_op_B1;   // sub_14e24: random&1 ne→jump, 0+2 bytes
    v2_vm_optable[0xB4] = v2_vm_op_B4;   // sub_14e57: addr bit eq→call-jump
    v2_vm_optable[0xB7] = v2_vm_op_B7;   // sub_14e8a: literal bit ne→call-jump
    v2_vm_optable[0xB9] = v2_vm_op_B9;   // sub_14eaa: addr bit ne→call-jump
    v2_vm_optable[0xBA] = v2_vm_op_BA;   // sub_14eba: indexed+1995 bit ne→call-jump
    v2_vm_optable[0xBB] = v2_vm_op_BB;   // sub_14eca: random&1 ne→call-jump
    v2_vm_optable[0xBF] = v2_vm_op_BF;   // sub_1515c: vikings sub_15fb1 + off_30C8E[0], 1 byte

    // Skip 1 byte
    v2_vm_optable[0x25] = v2_vm_op_25;  // anim load + off_30C8E[2] dispatch
    v2_vm_optable[0x28] = v2_vm_op_28;   // sub_14f27: tile-aligned position write, 2 modes + dispatches
    // 0x56, 0x57 registered below with full implementations

    // No bytecode consumed
    // 0x0C already set above
    v2_vm_optable[0x44] = v2_vm_op_44;    // sub_1246d: text display variant (sub_125fa instead of sub_125a3)
    v2_vm_optable[0x96] = v2_vm_op_96;  // store acc to 0x1995 — full logic
    v2_vm_optable[0x99] = v2_vm_op_bit_test_addr;  // sub_14b59→sub_1542a: ds:[addr] bit test
    // 0xD1 registered below as v2_vm_op_D1

    // Full implementations (state modifications)
    v2_vm_optable[0x18] = v2_vm_op_18;   // set velocity, 2 bytes
    v2_vm_optable[0x54] = v2_vm_op_load_acc_indexed_1995; // load acc, 1 byte
    v2_vm_optable[0x56] = v2_vm_op_56;   // store acc to field, 1 byte
    v2_vm_optable[0x57] = v2_vm_op_57;   // store acc to addr, 2 bytes
    v2_vm_optable[0x58] = v2_vm_op_58;   // store acc to indexed+1995, 1 byte
    v2_vm_optable[0x5A] = v2_vm_op_5A;   // add acc to addr, 2 bytes
    v2_vm_optable[0x60] = v2_vm_op_60;   // AND acc with addr, 2 bytes
    v2_vm_optable[0x62] = v2_vm_op_62;   // OR field with acc, 1 byte
    v2_vm_optable[0x67] = v2_vm_op_67;   // AND field with acc, 1 byte
    v2_vm_optable[0x68] = v2_vm_op_68;   // sub_14867: literal unsigned acc>=val→jump
    v2_vm_optable[0x79] = v2_vm_op_79;   // sub_14a7b: indirect eq→skip ne→jump
    v2_vm_optable[0x86] = v2_vm_op_86;   // sub_14aab: literal ne→skip eq→call-jump
    v2_vm_optable[0x88] = v2_vm_op_88;   // sub_14acb: indirect ne→skip eq→call-jump
    v2_vm_optable[0x96] = v2_vm_op_96;   // store acc to 0x1995
    v2_vm_optable[0xA9] = v2_vm_op_A9;   // indexed, ne skip else jump
    v2_vm_optable[0xAB] = v2_vm_op_AB;   // sub_14dc1: indexed+1995 ne→skip eq→jump
    v2_vm_optable[0x9A] = v2_vm_op_bit_test_indexed; // bit test, 2 bytes
    v2_vm_optable[0x69] = v2_vm_op_69;   // sub_14879: indexed (1B), unsigned acc>=val → jump
    v2_vm_optable[0x6D] = v2_vm_op_6D;   // sub_148c1: literal (2B), unsigned acc<val → jump
    v2_vm_optable[0x50] = v2_vm_op_50;  // sub_126a9: text position cmd, 2 mode bytes + dispatches
    v2_vm_optable[0x55] = v2_vm_op_55;  // sub_1466e: acc = random (LCG from shadow DS seed), 0 bytes
    v2_vm_optable[0xC7] = v2_vm_op_C7;  // sub_15268: write acc to state[idx*14+0], 0 bytes
    v2_vm_optable[0xC8] = v2_vm_op_C8;  // sub_1527b: write acc to state[idx*14+2], 0 bytes
    v2_vm_optable[0xC9] = v2_vm_op_C9;  // sub_1529a: AND acc 0xCDFF + state[idx*14+0xA], 0 bytes
    v2_vm_optable[0xCA] = v2_vm_op_CA;  // sub_152b3: write acc to state[idx*14+0xC], 0 bytes
    v2_vm_optable[0xB0] = v2_vm_op_B0;   // sub_14e14: sub_15445 (2B), eq→skip ne→jump
    v2_vm_optable[0xBC] = v2_vm_op_BC;   // sub_14681: SHL8 + store to indexed field, 1 byte
    v2_vm_optable[0xBD] = v2_vm_op_BD;   // SHL8+store, 2 bytes
    v2_vm_optable[0xBE] = v2_vm_op_BE;   // sub_146af: SHL8+store indexed+1995, 1 byte

    // Complex opcodes — full implementations
    v2_vm_optable[0x29] = v2_vm_op_29;   // sub_15017: tile write + mark dirty, 2 modes + 3 dispatches
    v2_vm_optable[0x2A] = v2_vm_op_2A;   // sub_15078: set lower tile bits + mark dirty
    v2_vm_optable[0x2B] = v2_vm_op_2B;   // sub_15039: set upper tile flags, no dirty mark
    v2_vm_optable[0x2C] = v2_vm_op_2C;   // sub_15f2c: collision search + jump, 3 bytes
    v2_vm_optable[0x2D] = v2_vm_op_2D;   // sub_15f25: continue collision search, 0 bytes
    v2_vm_optable[0x3B] = v2_vm_op_3B;   // sub_1524a: set sprite params, 2 bytes
    v2_vm_optable[0x4C] = v2_vm_op_4C;   // sub_14561: set color shading, 3 bytes
    v2_vm_optable[0x4D] = v2_vm_op_4D;   // sub_145b5: clear color shading, 0 bytes
    v2_vm_optable[0x5B] = v2_vm_op_5B;   // sub_14721: ADD acc to indexed+1995 field, 1 byte
    v2_vm_optable[0x5E] = v2_vm_op_5E;   // sub_1478b: SUB acc from indexed+1995 field, 1 byte
    v2_vm_optable[0x64] = v2_vm_op_64;   // sub_1480b: OR acc into indexed+1995 field, 1 byte
    v2_vm_optable[0x66] = v2_vm_op_66;   // sub_1483f: XOR acc with ds:[addr], 2 bytes
    v2_vm_optable[0x6E] = v2_vm_op_6E;   // sub_148d3: indexed (1B), unsigned acc<val → jump
    v2_vm_optable[0x70] = v2_vm_op_70;   // sub_148f7: indexed+1995 (1B), unsigned acc<val → jump
    v2_vm_optable[0x75] = v2_vm_op_75;   // sub_14a3b: indexed+1995 (1B), ne → skip, eq → jump
    v2_vm_optable[0x7A] = v2_vm_op_7A;   // sub_14a8b: indexed+1995 (1B), eq → skip, ne → jump
    v2_vm_optable[0x7F] = v2_vm_op_7F;   // sub_14963: indexed+1995 (1B), signed acc>=val → jump
    v2_vm_optable[0x80] = v2_vm_op_80;   // sub_1497b: random (0B), signed acc>=val → jump
    v2_vm_optable[0x84] = v2_vm_op_84;   // sub_149db: indexed+1995 (1B), signed acc>=val → skip
    v2_vm_optable[0x85] = v2_vm_op_85;   // sub_149f3: random (0B), signed acc>=val → skip
    v2_vm_optable[0x90] = v2_vm_op_90;   // sub_146d0: conditional ADD/SUB (bit 0x40), 1 byte
    v2_vm_optable[0x92] = v2_vm_op_92;   // sub_14713: hflip ADD/SUB indexed+1995, 1 byte
    v2_vm_optable[0x93] = v2_vm_op_93;   // sub_1473d: conditional SUB/ADD (bit 0x40), 1 byte
    v2_vm_optable[0x95] = v2_vm_op_95;   // sub_1477d: hflip SUB/ADD indexed+1995, 1 byte
    v2_vm_optable[0xCE] = v2_vm_op_CE;   // sub_152d6: viewport visibility → skip/jump, 2 bytes
    v2_vm_optable[0xD0] = v2_vm_op_D0;    // sub_15e7c: collision search setup + search, 3 bytes
    v2_vm_optable[0xD1] = v2_vm_op_D1;    // sub_15f17: collision search setup + search, 3 bytes

    v2_vm_optable[0xCC] = v2_vm_op_CC;  // sub_152de: viewport check (self), within→jump outside→skip2, 2 bytes
    v2_vm_optable[0xCD] = v2_vm_op_CD;  // sub_152ca: viewport check (linked obj), within→jump outside→skip2, 2 bytes
    v2_vm_optable[0xD4] = v2_vm_op_D4;  // sub_1531c: velocity from position delta, 2+ bytes (mode+threshold+dispatch)
    v2_vm_optable[0xD5] = v2_vm_op_D5;  // sub_178d6: sound play, 1 byte consumed (sound skipped for v2)
    v2_vm_optable[0xD6] = v2_vm_op_D6;  // sub_178f1: timer delay, 0 bytes (NOP for v2)
    v2_vm_optable[0xD7] = v2_vm_op_D7;  // sub_1787f: sound sequence, 3 bytes consumed (sound skipped)
    v2_vm_optable[0xC0] = v2_vm_op_C0;  // sub_1518a: vikings sub_15fbe + off_30C8E[0], 1 byte
    v2_vm_optable[0xC1] = v2_vm_op_C1;  // sub_151f2: vikings flip-aware obj + off_30C8E[0], 1 byte
    v2_vm_optable[0xC3] = v2_vm_op_C3;  // sub_15160: vikings sub_15fb1 + off_30C8E[2], 1 byte
    v2_vm_optable[0xC4] = v2_vm_op_C4;  // sub_1518e: vikings sub_15fbe + off_30C8E[2], 1 byte
    v2_vm_optable[0xC5] = v2_vm_op_C5;  // sub_151f6: vikings flip-inv obj + off_30C8E[2], 1 byte
    v2_vm_optable[0xC6] = v2_vm_op_C6;  // sub_151bc: vikings flip obj + off_30C8E[2], 1 byte

    v2_vm_table_initialized = true;
    printf("V2-VM: opcode table initialized\n");
}
