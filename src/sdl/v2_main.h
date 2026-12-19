// v2_main.h — what the program's entry gives the other modules: the command line's switches and the game build's
// clean exit. (The test build's entry is src/runtime/asm.cpp; it defines g_debug_mode for that build.)
#pragma once
#include <cstdint>

// --debug: the orig debug-build cheats (F4 INT 3, F5 / F6 level cheats — the original's conditional on word_286E2,
// ds:0x202, being non-zero) and the port's debug tools.
extern bool g_debug_mode;
// --max-frames of the game build (0 = unlimited): read by the frame-boundary stop (engine/loop.cpp) and the presenter's
// fallback (render_v2.cpp). The headless builds keep their own (headless_main.h).
extern int g_v2only_max_frames;
// The windowed game build's clean exit from the GAME thread: the golden dump, the MIDI dump, the flushes, _exit.
void v2_only_clean_exit(const char* why);
