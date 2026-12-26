// Translation unit of the generated executors of world-script chunk 0x1C2
// (tools/data/gen_transpile.py): the chunk executor — piece functions + router —
// and the anim executor, compiled apart from the engine so that the compiler's
// memory stays per chunk (see engine/vm_gen.h). The _entry functions are what
// the dispatchers of engine/vm_core.cpp call; without V2_GENCODE they report
// "not handled".
#include "../engine/vm_gen.h"
#ifdef V2_GENCODE
#include "chunk_01c2.gen.inc"
#include "anim_01c2.gen.inc"
bool v2_gen_exec_1c2_entry(V2VM& vm) { return v2_gen_exec_1c2(vm); }
bool v2_gen_anim_1c2_entry(V2VM& vm, uint16_t& anim_bx) { return v2_gen_anim_1c2(vm, anim_bx); }
#else
bool v2_gen_exec_1c2_entry(V2VM&) { return false; }
bool v2_gen_anim_1c2_entry(V2VM&, uint16_t&) { return false; }
#endif
