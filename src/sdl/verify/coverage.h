// coverage.h — what coverage.cpp gives the other files: the opcode coverage report and the count of what the
// interpreter loops still execute.
#pragma once
#include <cstdint>

// The opcode coverage report at exit.
void v2_dump_opcode_coverage();

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
void v2_interp_fallback_note(int which, uint16_t where);
extern uint64_t v2_op_main_count[256];
extern uint64_t v2_ch30c98_count[8];
