// palette.h — what palette.cpp gives the other files: the palette: fades, the cycling animations, the UI colours, the
// DAC writes.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState

void v2_pal_dac_write_10fe6(GameState& g);   // sub_10fe6: write full palette to VGA DAC.
void v2_pal_anim_10ffc(GameState& g);   // sub_10ffc: palette animation (underwater/lava cycling).
void v2_pal_fade_seq_10fa0(GameState& g);
void v2_pal_tick_reset(void);
void v2_pal_ui_cycle_101be(GameState& g);
void v2_pal_correct_10e99(GameState& g);
void v2_pal_fade_in_10f5d(GameState& g);

// The same for a caller that still holds the DS as a pointer (engine/loop.cpp, engine/level.cpp); they go when
// those files take a GameState.
inline void v2_pal_dac_write_10fe6(uint8_t* s) { GameState g{s}; v2_pal_dac_write_10fe6(g); }
inline void v2_pal_anim_10ffc(uint8_t* s)      { GameState g{s}; v2_pal_anim_10ffc(g); }
inline void v2_pal_fade_seq_10fa0(uint8_t* s)  { GameState g{s}; v2_pal_fade_seq_10fa0(g); }
inline void v2_pal_ui_cycle_101be(uint8_t* s)  { GameState g{s}; v2_pal_ui_cycle_101be(g); }
inline void v2_pal_correct_10e99(uint8_t* s)   { GameState g{s}; v2_pal_correct_10e99(g); }
inline void v2_pal_fade_in_10f5d(uint8_t* s)   { GameState g{s}; v2_pal_fade_in_10f5d(g); }
