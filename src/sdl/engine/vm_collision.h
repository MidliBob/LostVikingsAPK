// vm_collision.h — what vm_collision.cpp gives the other files: the collision checks and searches of the script VM
// with the opcodes that call them, and the collision VM (sub_15569).
#pragma once
#include <cstdint>
struct V2VM;

// Standalone sub_15fbe for use in game loop (before V2VM struct is defined).
bool v2_gameloop_obj_search_down_15fbe(uint8_t* ds, uint16_t filter_si, uint16_t obj_di);
void v2_coll_sweep_15530(uint8_t* shadow);
void v2_clear_coll_run_vm_15546(uint8_t* shadow);
void v2_vm_op_C0_j_scan_c0(V2VM& vm);
void v2_vm_op_C3_j_not_scan_up_vik(V2VM& vm);
void v2_vm_op_C4_j_not_scan_down_vik(V2VM& vm);
void v2_vm_op_C5_j_not_scan_x_vik_fwd(V2VM& vm);
void v2_vm_op_C6_j_not_scan_x_vik_back(V2VM& vm);
void v2_vm_op_31_j_probe_front2(V2VM& vm);
// sub_16390 (seg000 eips 0x6390..0x63AB): slope height diff.
int16_t v2_slope_diff_16390(uint8_t* shadow, uint16_t tile_ax, uint16_t x_si, uint16_t di);
void v2_vm_op_D0_j_search_vik_d0(V2VM& vm);
