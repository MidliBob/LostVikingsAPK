// v2_main.h — what the program's entry gives the other modules: the command line's switches and the game build's
// clean exit. (The test build's entry is src/runtime/asm.cpp; it defines g_debug_mode for that build.)
#pragma once
#include <cstdint>

// --debug: the orig debug-build cheats (F4 INT 3, F5 / F6 level cheats — the original's conditional on word_286E2,
// ds:0x202, being non-zero) and the port's debug tools.
extern bool g_debug_mode;
// --max-frames of the game build (0 = unlimited): read by the frame-boundary stop (engine/loop.cpp) and the presenter's
// fallback (presenter.cpp). The headless builds keep their own (headless_main.h).
extern int g_v2only_max_frames;
// The windowed game build's clean exit from the GAME thread: the golden dump, the MIDI dump, the flushes, _exit.
void v2_only_clean_exit(const char* why);

// Android app lifecycle (the JNI bridge in v2_main.cpp): pause the game thread + presenter, save on the game
// thread, resume or exit. The gates are called by the game thread (frame boundary = save-safe, blocking loops =
// not save-safe) and by the presenter; on other builds no request is ever made.
void v2_app_pause_gate(bool game_thread, bool safe_point);
bool v2_app_pause_requested(void);
bool v2_app_is_paused(void);
bool v2_app_is_paused_safe(void);
bool v2_app_wait_paused(int timeout_ms);
void v2_app_request_pause(void);
void v2_app_request_resume(void);
int  v2_app_request_save(void);
void v2_app_request_exit(void);
