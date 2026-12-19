// Translation unit of the generated executors of world-script chunk 0x1C3
// (tools/data/gen_transpile.py): the chunk executor — piece functions + router —
// and the anim executor, compiled apart from the engine so that the compiler's
// memory stays per chunk (see engine/vm_gen.h). The _entry functions are what
// the dispatchers of engine/vm_core.cpp call; without V2_GENCODE they report
// "not handled".
#include "../engine/vm_gen.h"
#ifdef V2_GENCODE
#include "chunk_01c3.gen.inc"
#include "anim_01c3.gen.inc"
bool v2_gen_exec_1c3_entry(V2VM& vm, int& max_ops) { return v2_gen_exec_1c3(vm, max_ops); }
bool v2_gen_anim_1c3_entry(V2VM& vm, uint16_t& anim_bx, int& max) { return v2_gen_anim_1c3(vm, anim_bx, max); }
#else
bool v2_gen_exec_1c3_entry(V2VM&, int&) { return false; }
bool v2_gen_anim_1c3_entry(V2VM&, uint16_t&, int&) { return false; }
#endif
