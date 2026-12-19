// vm_ops_compare.h — what vm_ops_compare.cpp gives the other files: the script VM's opcodes that test and branch: the
// accumulator against a value, the bit tests, the viewport checks.
#pragma once
#include <cstdint>
struct V2VM;

void v2_vm_op_CC(V2VM& vm);
void v2_vm_op_CD(V2VM& vm);
void v2_vm_op_85(V2VM& vm);
void v2_vm_op_6F(V2VM& vm);
void v2_vm_op_7B(V2VM& vm);
void v2_vm_op_8A(V2VM& vm);
void v2_vm_op_8F(V2VM& vm);
void v2_vm_op_B1(V2VM& vm);
void v2_vm_op_B4(V2VM& vm);
void v2_vm_op_B7(V2VM& vm);
void v2_vm_op_B9(V2VM& vm);
void v2_vm_op_BA(V2VM& vm);
void v2_vm_op_BB(V2VM& vm);
void v2_vm_op_AC(V2VM& vm);
void v2_vm_op_B6(V2VM& vm);
void v2_vm_op_B8(V2VM& vm);
