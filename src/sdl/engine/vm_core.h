// vm_core.h — what vm_core.cpp gives the other files: the script VM: its state, the interpreter loop of one object
// (sub_1424c), the entry of the generated executors, the per-frame pass over the objects (sub_14207) and the tile-map
// accessors of the opcodes.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState
struct V2VM;

// ============================================================================
// Opcode handler type
// ============================================================================
typedef void (*V2VMOpFn)(V2VM& vm);

extern uint16_t v2_pre_vm_32F_snapshot;
extern uint16_t v2_vm_di_track;
void v2_vm_pass_14207_init(GameState& g);
void v2_vm_pass_14207(GameState& g);
void v2_vm_reset_frame_state(uint8_t* real_ds);   // real_ds: the original's DS (test mode notes where it is), not the game's state
extern V2VMOpFn v2_vm_optable[256];
extern bool v2_vm_table_initialized;
extern int v2_13fc2_count;
void v2_vm_execute_object(GameState& g, uint16_t obj_idx);
#ifdef V2_GENCODE
int v2_gencode_enabled();
bool v2_gen_anim_dispatch(V2VM& vm, uint16_t& anim_bx, int& max);
#endif
