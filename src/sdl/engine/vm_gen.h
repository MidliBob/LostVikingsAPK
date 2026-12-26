// vm_gen.h — the script VM's state, which the engine's VM files (vm_core, vm_ops,
// vm_collision, vm_anim) and the generated executors share.
//
// The transpiled world-script executors (src/sdl/gen/chunk_01cN.gen.inc, the
// anim executors anim_01cN.gen.inc; tools/data/gen_transpile.py) used to be
// #included into the engine's single translation unit. That unit (54 MB of
// generated source) needs more than 7 GB under gcc -O2 — the GitHub runners lost
// the Windows builds to it, and a local gcc build was impossible. They now compile
// per chunk in src/sdl/gen/exec_01cN.cpp, which include this header: the VM
// state (struct V2VM), the accumulator proxy, the anim command ring, the executor
// macros (G_PRE/G_POST) and the declarations of every engine helper the
// generated code calls (v2_vm_gen_decls.gen.inc, kept by
// tools/data/gen_vm_decls.py). Nothing here changes behaviour: the helpers
// merely gained external linkage, the executors are the same instruction
// blocks in piece functions.
#ifndef V2_VM_GEN_H
#define V2_VM_GEN_H
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "v2_render_funcs.h"  // v2_m2c_base
#include "v2_ds_layout.h"
#include "v2_gamestate.h"     // v2gs, g_gs_evac, the evac mirror
#include "v2_obj_view.h"      // ObjRef (its u16/w16 are defined in engine/vm_core.cpp)
#include "engine/loop.h"      // v2_dbg_pre_vm_iter (the game-frame counter)
#include "engine/memory.h"    // V2_VM_SHADOW_SIZE
#include "engine/watch.h"     // the instruction's two watch points of the macros below
#include "debug/probes.h"     // v2_probe_obj_trace of G_POST
#include "engine/words.h"

// (the text accessors v2_text_ptr_of / v2_text_byte the inlined op 41/44 call
// are declared with the other helpers in v2_vm_gen_decls.gen.inc, generated
// by tools/data/gen_vm_decls.py from the executors' calls)
extern uint8_t* v2_vm_acc_base;       // the active shadow the accumulator lives in (engine/vm_core.cpp)

// stage-4: the accumulator lives on the typed carrier. The proxy keeps the
// 159 call sites reading/writing naturally while every store goes
// member+image (write-through) via the mirror. acc_base may point at a
// fn-test shadow — evac_on() is false there and the flat path is used.
struct V2AccProxy {
    // FLIPPED (wave 9): reads come from the carrier member; the fn-test
    // shadows are not canonical and keep the flat path.
    operator uint16_t() const {
        const uint8_t* b = v2_vm_acc_base;
        if (v2_gs_evac_on(b)) {
            uint16_t img = ld16u(b + DS_ACCUMULATOR);
            if (g_gs_evac.accumulator != img)
                v2_gs_evac_read_desync("accumulator", DS_ACCUMULATOR, g_gs_evac.accumulator, img);
            return g_gs_evac.accumulator;
        }
        return ld16u(b + DS_ACCUMULATOR);
    }
    V2AccProxy& operator=(uint16_t v) {
        uint8_t* b = v2_vm_acc_base;
        if (v2_gs_evac_on(b)) g_gs_evac.accumulator = v;
        st16(b + DS_ACCUMULATOR, v);
        return *this;
    }
    V2AccProxy& operator&=(uint16_t v)  { return *this = (uint16_t)((uint16_t)*this & v); }
    V2AccProxy& operator<<=(int sh)     { return *this = (uint16_t)((uint16_t)*this << sh); }
};
extern V2AccProxy v2_vm_accumulator;

extern uint16_t v2_trace_object;      // V2_TRACE_OBJECT=<hex>: G_POST prints that object's steps (v2_probe_obj_trace, debug/probes.h)

// The anim commands run so far — by the anim cmd loop and by the anim executors alike (engine/vm_anim.cpp).
// Free-running: test mode's listener takes each frame's share (verify/watch.cpp, v2_watch_vm_end).
extern uint32_t v2_v2_anim_cmd_count;
extern uint64_t v2_op_anim_count[32]; // anim cmds (cmd <= 0x1A)
// Debug ring buffer for anim cmd trace (last N commands before error)
struct AnimCmdTrace {
    uint8_t cmd;
    uint16_t handler;
    uint16_t bx_before;
    uint16_t bx_after;
};
extern AnimCmdTrace v2_anim_trace[16];
extern int v2_anim_trace_idx;

// ============================================================================
// VM State
// ============================================================================
struct V2VM {
    GameState& g;         // The state the scripts run on: every operand read and store of the VM goes through it
    // The state's image under its two old names, for the code that still takes a pointer (they were one pointer
    // at every site that built a VM); they go when nothing names them.
    uint8_t* ds;
    uint8_t* shadow;
    uint8_t* es = nullptr;      // Current code segment pointer
    uint8_t* cs_base = nullptr; // CS segment base (seg000 = m2c_base + 0x1A20)
    uint16_t obj = 0;     // Current object index
    uint16_t pc = 0;      // Bytecode pointer
    bool running = false; // False when opcode 0x00 yields
    bool carry = false;   // Carry flag (set by animation load functions)
    int slot = 0;         // Object slot index (obj / 2)
    explicit V2VM(GameState& state) : g(state), ds(state.ds), shadow(state.ds) {}
    // Shadow SI register: NOT carried across opcodes — the orig
    // dispatcher rewrites si = opcode*2 at every fetch (loc_142a6). Handlers'
    // local si writers (channel getters, 12515 tail) update it; the op
    // 41/44/45 ch6/7 escapes store it into [bx+0x1DA9].
    uint16_t si_track = 0;
    // Shadow DI register: mirrors the 8086 DI value the orig VM
    // carries across opcodes/objects. Written by the deterministic DI writers
    // (ch3 field addressing, search scans, per-opcode MOV di sites) and read
    // by the ch6/7 escape paths of op 41/44/45, which store the STALE di into
    // the command buffer word [bx+0x1DAB] (the orig continues through the
    // wrapper writes with whatever di held at escape time).
    uint16_t di_track = 0;
    // DX clobber model for the ch4 getter (sub_12312 Path1, divergence №40):
    // MOV edx,15A4E35h (0x231E) + MUL edx (0x2324) leave EDX = high32 of
    // seed*0x15A4E35 — the real 386 destroys DX inside the RNG fetch. Opcode
    // bodies that keep a value in DX across a later dispatch (op27 X @0x4F11,
    // op29 Y @0x5025) must replace it with ch4_mul_dx when the LAST dispatch
    // took the ch4 Path1 route. Path2 (LFSR, [0x42C]!=0) clobbers only AX.
    // (EAX's high half also survives as low16(new_seed) after ROR — no 16-bit
    // VM path ever reads it, so it is not modelled.)
    // The dispatcher clears the flag before every dispatch.
    bool     ch4_mul_clobber = false;
    uint16_t ch4_mul_dx = 0;

    // Bytecode read helpers
    uint8_t  read_u8()  { uint8_t  v = es[pc]; pc += 1; return v; }
    uint16_t read_u16() { uint16_t v = ld16u(es + pc); pc += 2; return v; }

    // DS read: the state's word at an address (at FFFFh its high byte is the one behind the segment, as the
    // original's read takes it)
    uint16_t ds_read(uint16_t addr) {
        uint16_t v = g.word(addr);
        // co-op (v2_coop.h): the executing object's view of the input / active-viking words
        if (g_v2_coop_players > 1 && V2_COOP_VIRT(addr)) v = v2_coop_view(addr, v, g.ds);
        return v;
    }

    // DS write: the state's word at an address
    void ds_write(uint16_t addr, uint16_t val) {
        if (addr < V2_VM_SHADOW_SIZE - 1) {
            // The store is reported while a listener is armed (engine/watch.h) — the V2_NEXTLVL_TRACE=1
            // forensics channel of the writes into DS_LEVEL_LOAD listens here.
            if (v2_watch_ds_write_armed) v2_watch_ds_write(obj, pc, addr, val, g.ds);
            // (interpreter bodies and helpers reach the fields with computed addresses: the state's store puts
            // the word into the members that own its bytes)
            g.word(addr, val);
        } else {
            // A word at the segment's last byte (FFFFh). The original's store — MOV [ea], reg with a 16-bit ea —
            // puts the low byte there and the high byte into the byte behind the segment: that one is no part
            // of the DS and of nothing the shadow holds, the low byte is the DS's own. (The store was dropped
            // whole; the unit of sub_16235 found it once its wrapper ran this function: [di+1B25h] at FFFFh.)
            ds_write_b(addr, (uint8_t)val);
        }
    }

    // DS byte write
    void ds_write_b(uint16_t addr, uint8_t val) {
        // a uint16_t address is always inside the segment
        g.byte(addr, val);
    }

    // Field access for current object
    uint16_t field_r(uint16_t offset) { return ds_read(obj + offset); }
    void     field_w(uint16_t offset, uint16_t val) { ds_write(obj + offset, val); }

    // Global access
    uint16_t global_r(uint16_t offset) { return ds_read(offset); }
    void     global_w(uint16_t offset, uint16_t val) { ds_write(offset, val); }
};

// The engine's helpers the generated code calls (external linkage; the list is
// derived from the generated files by tools/data/gen_vm_decls.py).
#include "gen/v2_vm_gen_decls.gen.inc"
// sub_13809's replica takes the game's state (engine/objects.cpp). The executors, op 14 and the level's load still
// hold the image's pointer: this overload is theirs until they name the state.
inline int32_t v2_spawn_object_13809(uint8_t* s, uint16_t code_seg_idx, uint16_t di_spawn, uint16_t si_anim) { GameState g{s}; return v2_spawn_object_13809(g, code_seg_idx, di_spawn, si_anim); }

// Entry points of the per-chunk translation units (src/sdl/gen/exec_01cN.cpp).
bool v2_gen_exec_1c1_entry(V2VM& vm, int& max_ops);
bool v2_gen_exec_1c2_entry(V2VM& vm, int& max_ops);
bool v2_gen_exec_1c3_entry(V2VM& vm, int& max_ops);
bool v2_gen_exec_1c4_entry(V2VM& vm, int& max_ops);
bool v2_gen_exec_1c5_entry(V2VM& vm, int& max_ops);
bool v2_gen_exec_1c6_entry(V2VM& vm, int& max_ops);
bool v2_gen_anim_1c1_entry(V2VM& vm, uint16_t& anim_bx, int& max);
bool v2_gen_anim_1c2_entry(V2VM& vm, uint16_t& anim_bx, int& max);
bool v2_gen_anim_1c3_entry(V2VM& vm, uint16_t& anim_bx, int& max);
bool v2_gen_anim_1c4_entry(V2VM& vm, uint16_t& anim_bx, int& max);
bool v2_gen_anim_1c5_entry(V2VM& vm, uint16_t& anim_bx, int& max);
bool v2_gen_anim_1c6_entry(V2VM& vm, uint16_t& anim_bx, int& max);

#ifdef V2_GENCODE
// The executor macros: every generated instruction is G_PRE(pc, op) ... G_POST(pc, op). An instruction reports
// itself at its two ends (engine/watch.h, v2_watch_vm_step_begin / _end) as the interpreter's loop does: test mode
// records its trace there — the DS hashes before, the record after — and the game is built without a listener.
#define G_PRE(PC, OP) \
        if (--max_ops < 0) return true; \
        { const uint16_t _pcb = (PC); \
          const uint16_t _accb = v2_vm_accumulator; \
          const V2WatchStep _ws = v2_watch_vm_step_begin(vm.shadow, vm.obj); \
          v2_pcdump_note(vm.shadow, (PC), (OP)); \
          vm.pc = (uint16_t)((PC) + 1); \
          vm.si_track = (uint16_t)((OP) << 1);
#define G_POST(PC, OP) \
          v2_watch_vm_step_end(_ws, vm.shadow, vm.obj, vm.slot, (OP), _pcb, vm.pc, _accb, v2_vm_accumulator, vm.es); \
          if (vm.obj == v2_trace_object) v2_probe_obj_trace(vm, (OP), _pcb, _accb); \
          if (!vm.running) return true; }
#endif // V2_GENCODE

#endif // V2_VM_GEN_H
