// vm_trace.h — what vm_trace.cpp gives the other files: the VM traces of test mode: per-opcode records of both sides,
// the replay verify.
#pragma once
#include <cstdint>

// The VM replay verify — the mirror's handler run on the original's exact state: from the original's VM loop after
// each opcode, from its loc_142a2 (the object's es + pc at init), and per anim command.
void v2_vm_replay_verify(uint8_t* ds_before, uint8_t* ds_after, uint8_t* es_ptr, uint16_t obj_idx, int step, uint8_t opcode, uint16_t pc_before, uint16_t acc_before, uint16_t orig_pc_after, uint16_t orig_acc_after);
void v2_vm_verify_init(uint16_t obj_idx, uint16_t orig_es, uint16_t orig_pc, uint16_t orig_obj42);
void v2_vm_replay_anim_cmd(uint8_t* ds_before, uint8_t* ds_after, uint8_t* es_ptr, uint16_t obj_idx, uint8_t cmd, uint16_t bx_before, uint16_t bx_after);
extern int g_v2_verify_step;
// The VM traces of a frame, compared by index at the barrier: the original's lengths (reset before its main VM), its
// anim command count, the per-object step counter, a record of the collision VM's trace (from the sub_15569
// dispatcher after each opcode) and of the collision pass's write ring.
extern int orig_trace_len;
extern int orig_coll_trace_len;
extern int v2_orig_anim_cmd_count;
extern uint16_t v2_vm_step_per_obj[128];
// The per-slot ring of the mirror's instructions (the listener's v2_watch_vm_step_end writes it).
struct V2VMTraceEntry {
    uint8_t  opcode;
    uint16_t pc_before;  // PC before opcode dispatch (after reading opcode byte)
    uint16_t pc_after;   // PC after opcode execution
    uint16_t acc_before; // accumulator BEFORE opcode
    uint16_t acc_after;  // accumulator AFTER opcode
    uint16_t es_seg;     // es segment value at this opcode
};
constexpr int V2_VM_TRACE_MAX = 512;
extern V2VMTraceEntry v2_vm_trace[128][V2_VM_TRACE_MAX]; // per object slot
extern int v2_vm_trace_count[128];
void v2_coll_trace_record_orig(uint16_t obj, uint8_t opcode, uint16_t pc_before, uint16_t pc_after, uint8_t* ds);
void orig_coll_ring_push(int frame, uint16_t obj, uint16_t addr, uint8_t op, uint16_t pc, uint16_t pre, uint16_t post);

// A record of the mirror's VM trace with the DS and object hashes taken before the opcode (the listener's
// v2_watch_vm_step_end, at the end of an instruction of the interpreter's loop and of the executors' G_POST).
void v2_vm_trace_record_v2_ext(uint16_t obj, uint16_t step, uint8_t opcode, uint16_t pc_before, uint16_t pc_after, uint16_t acc_before, uint16_t acc_after, uint8_t* ds, uint32_t ds_hash_before, uint32_t obj_hash_before);

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
void v2_coll_ring_push(int frame, uint16_t obj, uint16_t addr, uint8_t op, uint16_t pc, uint16_t pre, uint16_t post);
void v2_coll_ring_dump(int target_frame, const char* tag);
void orig_coll_ring_dump(int target_frame, const char* tag);
extern int v2_trace_len;
extern int v2_coll_trace_len;
void v2_coll_trace_record_v2(uint16_t obj, uint8_t opcode, uint16_t pc_before, uint16_t pc_after, uint8_t* ds);
void v2_vm_coll_trace_compare();
void v2_vm_trace_record_v2(uint16_t obj, uint16_t step, uint8_t opcode, uint16_t pc_before, uint16_t pc_after, uint16_t acc_before, uint16_t acc_after, uint8_t* ds);
void v2_vm_trace_compare();
