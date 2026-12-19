// level.h — what level.cpp gives the other files: loading a level: the head, the templates, the sprite and animation
// banks, the first render.
#pragma once
#include <cstdint>

extern bool v2_console_variant;
extern uint8_t v2_115d2_snapshot[0x10000];
extern bool v2_115d2_snapshot_valid;
// v2_load_chunk_10cd8: exact copy of orig sub_10cd8 (read_and_display_raw_chunk).
void v2_load_chunk_10cd8(uint8_t* shadow, uint16_t ax, uint16_t di);
void v2_save_game_1450b(uint8_t* s, uint8_t al, uint16_t si, uint16_t di);   // sub_1450b (seg000): save game state.
void v2_viking_health_init_12ce4(uint8_t* s);
extern bool v2_gen_tmpl_dirty;
void v2_load_level_11080(uint8_t* s);
bool v2_load_exe_ds();
