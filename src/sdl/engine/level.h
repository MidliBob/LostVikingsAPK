// level.h — what level.cpp gives the other files: loading a level: the head, the templates, the sprite and animation
// banks, the first render.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState

extern bool v2_console_variant;
// v2_load_chunk_10cd8: exact copy of orig sub_10cd8 (read_and_display_raw_chunk).
void v2_load_chunk_10cd8(GameState& g, uint16_t ax, uint16_t di);
void v2_save_game_1450b(GameState& g, uint8_t al, uint16_t si, uint16_t di);   // sub_1450b (seg000): save game state.
void v2_viking_health_init_12ce4(GameState& g);
extern bool v2_gen_tmpl_dirty;
void v2_load_level_11080(GameState& g);
bool v2_load_exe_ds();

// The same for a caller that still holds the DS as a pointer; they go when those callers take a GameState.
inline void v2_save_game_1450b(uint8_t* s, uint8_t al, uint16_t si, uint16_t di) { GameState g{s}; v2_save_game_1450b(g, al, si, di); }
inline void v2_load_level_11080(uint8_t* s) { GameState g{s}; v2_load_level_11080(g); }
