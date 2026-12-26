// startup.h — what startup.cpp gives the other files: startup and exit: the DOS-side initialisation, the archive, the
// fatal and the quit paths.
#pragma once
#include <cstdint>
#include <SDL2/SDL.h>
#include "v2_gamestate.h"   // GameState

// Init shadow DS from real DS — call BEFORE sub_11080 to capture pre-init state
void v2_vm_init_shadow_early(uint16_t ds_val);
// Run v2 init chain (sub_11080 equivalent) on shadow DS
void v2_vm_run_init(uint16_t ds_val);

// A fatal exit raised by the game thread (sub_10dba's mirror) shows its console text in a message box: v2_main.cpp
// calls this after the presenter loop, on the thread a message box belongs to (v2_main.cpp sets the id at its start).
void v2_fatal_box_at_exit(void);
extern SDL_threadID v2_main_thread_id;

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
void v2_quit_to_dos_10e35(GameState& g);
void v2_fatal_10dba(GameState& g, uint16_t msg_off, uint16_t code);
uint16_t v2_dos_err_read(int e);
uint16_t v2_dos_err_seek(int e);
void v2_startup(GameState& g);

// The same for a caller that still holds the DS as a pointer; they go when those callers take a GameState.
inline void v2_quit_to_dos_10e35(uint8_t* s) { GameState g{s}; v2_quit_to_dos_10e35(g); }
inline void v2_fatal_10dba(uint8_t* s, uint16_t msg_off, uint16_t code) { GameState g{s}; v2_fatal_10dba(g, msg_off, code); }
inline void v2_startup(uint8_t* s) { GameState g{s}; v2_startup(g); }
