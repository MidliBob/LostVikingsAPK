// engine.cpp — the game's own engine: its parts and the object that names them.
#include "engine/engine.h"
#include "engine/memory.h"
#include "v2_ail.h"
#include "v2_gamestate.h"
#include "v2_render_funcs.h"

// The game's engine (engine/engine.h): the level's segments and the rest of what the port keeps for the running
// game beside its DS. Its big parts are objects of their own — zero-initialized blocks of the executable's BSS —
// which the engine names. The game's state names the engine (g_game.eng, engine/memory.cpp), and so does every
// state made without an engine of its own.
namespace {
V2FarMemory g_far_memory;
V2Frame g_frame;
V2Pages g_pages;
V2Video g_video;
V2SoundWorld g_sound{true};   // the game's world is the audible one: its driver's port writes reach the chip (v2_ail.h)
}
Engine g_engine{g_far_memory, g_frame, g_pages, g_video, g_sound, true};   // the front engine: the process's devices are its host (engine/host.h)

V2EngineParts::V2EngineParts()
    : mem(new V2FarMemory()), frame(new V2Frame()), pages(new V2Pages()), video(new V2Video()), sound(new V2SoundWorld()) {}
V2EngineParts::~V2EngineParts() { delete sound; delete video; delete pages; delete frame; delete mem; }
