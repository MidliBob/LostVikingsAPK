// vm_ops_sound.h — what vm_ops_sound.cpp gives the other files: the script VM's sound opcodes.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState
struct V2VM;

void v2_vm_op_D6_music_fade_out(V2VM& vm);
