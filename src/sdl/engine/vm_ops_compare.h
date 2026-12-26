// vm_ops_compare.h — what vm_ops_compare.cpp gives the other files: the script VM's opcodes that test and branch: the
// accumulator against a value, the bit tests, the viewport checks.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState
struct V2VM;

void v2_vm_op_CC_j_in_viewport_self(V2VM& vm);
void v2_vm_op_CD_j_in_viewport_partner(V2VM& vm);
void v2_vm_op_85_jl_rand(V2VM& vm);
void v2_vm_op_6F_jb_glob(V2VM& vm);
void v2_vm_op_7B_jne_rand(V2VM& vm);
void v2_vm_op_8A_calle_rand(V2VM& vm);
void v2_vm_op_8F_callne_rand(V2VM& vm);
void v2_vm_op_B1_jne_bit_rand(V2VM& vm);
void v2_vm_op_B4_calle_bit_glob(V2VM& vm);
void v2_vm_op_B7_callne_bit_imm(V2VM& vm);
void v2_vm_op_B9_callne_bit_glob(V2VM& vm);
void v2_vm_op_BA_callne_bit_partner(V2VM& vm);
void v2_vm_op_BB_callne_bit_rand(V2VM& vm);
void v2_vm_op_AC_je_bit_rand(V2VM& vm);
void v2_vm_op_B6_calle_bit_rand(V2VM& vm);
void v2_vm_op_B8_callne_bit_self(V2VM& vm);
