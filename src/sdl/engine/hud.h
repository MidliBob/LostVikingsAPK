// hud.h — what hud.cpp gives the other files: the HUD band, the inventory and the pause menu, the choice of the
// active viking.
#pragma once
#include <cstdint>

void v2_viking_death_next_12e16(uint8_t* s);
void v2_viking_cycle_12e79(uint8_t* s);   // sub_12e79: gate — byte ds:0x25BA != 0 → sub_12e84.
void v2_viking_proximity_11f47(uint8_t* s);
void v2_hud_update_11792(uint8_t* s);
uint16_t v2_hud_init_1133a(uint8_t* s, uint16_t di);   // sub_1133a: init HUD from spawn table extension.
void v2_viking_blink_10813(uint8_t* shadow);
void v2_flash_timers_12d2c(uint8_t* s);
void v2_active_viking_init_11784(uint8_t* s);   // sub_11784: init active viking.
void v2_hud_full_reinit_117ad(uint8_t* s);
void v2_portrait_sync_11b0b_per_frame(uint8_t* s);
// sub_12E2D (seg000 6065-6099): pick the viking to control.
uint16_t v2_viking_pick_next_12e2d(uint8_t* s, uint16_t si);
// sub_11CBB (seg000 3719-3989): pause-menu inventory interaction, one frame.
bool v2_pause_items_11cbb(uint8_t* shadow);
void v2_selector_blink_11c52(uint8_t* s);   // sub_11c52 mirror: pause selector blink animation.
