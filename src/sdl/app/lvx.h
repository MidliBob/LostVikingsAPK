// lvx.h — what lvx.cpp gives the other files: the LVX trailer: the extra level slots, the scenes and their flags.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState

// The LVX trailer (extra level slots, scenes and their flags; v2_lvx.h): the parser of a loaded exe_static image,
// the flags of a slot (0 = a canonical slot / no trailer), and whether the slot in the game state (ds:0x25AD) is an
// LVX full-screen scene.
void v2_lvx_load(const uint8_t* img, uint32_t size);
uint16_t v2_lvx_flags(uint16_t level);
int v2_scene_fullscreen(void);

int v2_view_rows(void);           // 176 / 200 (LVX scene) / 224 (LVX_TALL224 level)
// The rows of the erase passes' window (the pair of v2_erase_cols, engine/camera.h): the page's 0x19 rows,
// 0x1E on an LVX_TALL224 level — what sub_1C8F1's mirror, the compositor's page-word window and
// the bake already took; sub_1DE05 pass 2 and sub_1DF6A part 2 scanned 0x19 there until
// 2026-10-07, so a sprite in the rows below 200 px of the console finale (the crowd at y = 192)
// was never erased and left a record per animation frame behind (4 per slot at frame 1400).
static inline int v2_erase_rows(void) { return v2_view_rows() == 224 ? 0x1E : 0x19; }

struct V2LvxEntry { uint16_t level, hdr_cid, tmpl_cid; uint8_t pw[4];
                    uint16_t demo_cid; uint16_t flags; uint8_t trio[18];
                    uint16_t pin_x, pin_y; };
// pin_x / pin_y: the camera pin (viewport x / y in px) of a CAMLOCK slot — the
// scene map's off-screen left room columns plus the padding that keeps the
// Genesis composition's room quads 16-aligned (tools/assets/genesis_scene.py
// layout(); smd2pc.py build_genesis_backdrop writes the map, integrate_snes.py
// the record). An LVX5 record carries the pin in fields of its own; the LVX3/
// LVX4 images packed it into flags bits 4-11 / 12-15, where the flag bits added
// later (LVX_ALT 0x10 .. LVX_TALL224 0x80) collided with it — found 2026-09-06:
// slot 53's pin_x 84 = 0x54 read as LVX_CONSOLE, so v2_lvx_find skipped the
// scene (no pin, no full screen, no trio), and LVX_PALTICK3 landed in the pin
// of all five scenes (+2 px). v2_lvx_load decodes a legacy image the only
// consistent way — a CAMLOCK record's high bits are its pin, nothing else.

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
void v2_lvx_pin_camera(GameState& g);
void v2_gen_tmpl_check(GameState& g, uint16_t chunk, const uint8_t* p, uint32_t n);
extern V2LvxEntry v2_lvx[32];
extern int v2_lvx_count;
const V2LvxEntry* v2_lvx_find(uint16_t level);
const V2LvxEntry* v2_lvx_find_alt(uint16_t level, uint16_t kind);
uint16_t v2_lvx_demo_cid(uint16_t level);
