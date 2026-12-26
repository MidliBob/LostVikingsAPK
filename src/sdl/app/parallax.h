// parallax.h — what parallax.cpp gives the other files: the parallax layer of the console levels: load and tick.
#pragma once
#include <cstdint>
#include <memory>
#include "v2_gamestate.h"   // GameState

// UX stage 2: the SNES parallax layer (display lane only — never touches DS,
// the shadow VGA or the canon replays). Loaded per level from the head copy
// in DS (0x25EC map chunk, 0x25EE tile chunk, 0x25F2/0x25F4 = fx/fy), see
// tools/assets/parallax_snes.py for the chunk formats and the measured model:
//   par = (cam * f) >> 8 per axis (8.8), bit 15 = autoscroll at f/256 px per
//   console frame — kept time-true at the 70 Hz tick: acc += f*6 per tick,
//   px = acc / 1792 (= f/256 * 60/70).
struct V2ParallaxLayer {
    bool     on;        // level has a layer and V2_PARALLAX != 0
    uint16_t w, h;      // map size in 8x8 tiles
    uint16_t fx, fy;    // head +0x3F / +0x41
    uint32_t acc_x, acc_y;   // autoscroll accumulators, units of 1/1792 px
    uint32_t off_x, off_y;   // phase offsets in px: optional map trailer [off_x u16][off_y u16]
                             // after the cells (the Genesis scenes' self-driven plane B starts at
                             // the console's own phase; 0 when the trailer is absent)
    uint32_t ntiles;
    const uint8_t*  tiles;   // ntiles x 64 pixels (nibbles, 0 = transparent)
    const uint16_t* map;     // w*h cells: idx | pal<<10 | prio<<13 | hf<<14 | vf<<15
};
extern V2ParallaxLayer v2_parallax;   // the game thread's: the layer of the level it runs
// The layer's tiles and cells (v2_parallax.tiles / .map) stand in a block that is never written once a load has
// published it: the next load makes a new block. A flip's snapshot keeps a copy of the layer and the block that
// copy points into (compose.cpp), so the presenter paints a flip with that flip's layer while the game thread
// loads the next level's.
std::shared_ptr<const void> v2_parallax_hold();

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
bool v2_parallax_read_private(uint16_t cid, uint8_t* dest, uint32_t max_size, uint32_t* out_len);
void v2_parallax_load(GameState& g);
void v2_parallax_tick();

// The same for a caller that still holds the DS as a pointer; they go when those callers take a GameState.
inline void v2_parallax_load(uint8_t* s) { GameState g{s}; v2_parallax_load(g); }
