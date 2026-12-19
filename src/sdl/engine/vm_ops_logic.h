// vm_ops_logic.h — what vm_ops_logic.cpp gives the other files: the script VM's opcodes that act: the accumulator and
// field arithmetic, flips, velocity and position, spawn and despawn, tiles, palette, the password pair.
#pragma once
#include <cstdint>
struct V2VM;

void v2_vm_op_11(V2VM& vm);
void v2_vm_op_3A(V2VM& vm);
void v2_vm_op_09(V2VM& vm);
void v2_vm_op_1B(V2VM& vm);
void v2_vm_op_15(V2VM& vm);
void v2_flip_pair_for_resolve(uint8_t* shadow, uint16_t si, uint16_t flags_xor);
void v2_vm_op_0C(V2VM& vm);
void v2_vm_op_0D(V2VM& vm);
void v2_despawn_13c93(V2VM& vm, uint16_t di);   // 0x10 (sub_14327): Destroy object via sub_13c93 + exit VM.
void v2_vm_op_17(V2VM& vm);
void v2_vm_op_95(V2VM& vm);
void v2_vm_op_9F(V2VM& vm);
void v2_vm_op_A0(V2VM& vm);
void v2_vm_op_A1(V2VM& vm);
void v2_vm_op_A2(V2VM& vm);
void v2_vm_op_A4(V2VM& vm);
void v2_vm_op_A5(V2VM& vm);
void v2_vm_op_A6(V2VM& vm);
void v2_vm_op_A7(V2VM& vm);
void v2_vm_op_9B(V2VM& vm);
void v2_vm_op_BE(V2VM& vm);
void v2_vm_op_A3(V2VM& vm);
