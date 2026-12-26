// camera.h — what camera.cpp gives the other files: the viewport: scroll limits, the camera's follow and scroll
// steps, what scrolls in.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState

extern int v2_view_w;             // the loaded level's view width (0x140, or the WIDE option's, clamped to the map)
// WIDE (2026-10-07): the columns of the erase passes' window. The original's sub_1DE05 pass 2,
// sub_1C8F1 and sub_1DF6A part 2 walk the 0x2B columns of the VGA page from the camera's scroll
// column — the 344 px the page holds (320 shown, a pel pan, two cells of slack). A wide view
// shows cells beyond them (the wing past 344 px), where nothing was ever restored: the page lists
// keep a record there until its slot's next one (v2_page_list_bake's wing rule), so the image of
// an object removed in the wing — an item picked up, an arrow, a dying enemy at the right edge of
// the view — stayed until the camera moved (level 5 at 426 px: the items at x = 338 / 346 with the
// camera at 0 kept their records on two pages after the pickup, their slots inactive). The three scans and the
// bake's window take the view's columns: 0x2B plus the wing's cells (51 at 384, 57 at 426); the
// VGA byte copies stay within the page's 0x56 bytes per row (a wing cell has no VGA address), the
// page-list copies take the whole span. At 320 this is 0x2B, every path byte for byte the original.
static inline int v2_erase_cols(void) { return 0x2B + (v2_view_w > 0x140 ? (v2_view_w - 0x140 + 7) >> 3 : 0); }

// UX stage 9: the view height of the loaded level in px — 0xB0 (176, the orig VGA split) on every canonical level,
// 224 on an LVX_TALL224 variant. Set by v2_load_template; read by sub_113b0 / 113d8's mirrors and the sprite culling.
extern int v2_view_h_cur;

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
// sub_113b0: init scroll limits from map dimensions (word_2AABC/word_2AABE = ds:0x25DC/0x25DE).
void v2_scroll_limits_113b0(GameState& g);
void v2_viewport_init_113d8(GameState& g);   // sub_113d8: init viewport + scroll from active viking position.
// sub_173c7: build FS (render tilemap) from ES (game tilemap) + GS (tile graphics).
void v2_scroll_init_173c7(GameState& g);
void v2_scroll_spawn_tracker_1673c(GameState& g);
void v2_viewport_bounds_139ef(GameState& g);   // sub_139ef (seg000 eips 0x39ef..0x3a0d): full viewport spawn bounds.
void v2_scroll_spawn_up_13a14(GameState& g);
void v2_scroll_spawn_down_13a34(GameState& g);
void v2_scroll_spawn_right_13a54(GameState& g);
void v2_scroll_spawn_left_13a74(GameState& g);
void v2_scroll_step1_10704(GameState& g);
void v2_scroll_step2_10753(GameState& g);
void v2_camera_follow_1064b(GameState& g);
void v2_scroll_tracker_16661(GameState& g);

// The same for a caller that still holds the DS as a pointer; they go when those callers take a GameState.
inline void v2_scroll_limits_113b0(uint8_t* s) { GameState g{s}; v2_scroll_limits_113b0(g); }
inline void v2_viewport_init_113d8(uint8_t* s) { GameState g{s}; v2_viewport_init_113d8(g); }
inline void v2_scroll_init_173c7(uint8_t* s) { GameState g{s}; v2_scroll_init_173c7(g); }
inline void v2_scroll_spawn_tracker_1673c(uint8_t* s) { GameState g{s}; v2_scroll_spawn_tracker_1673c(g); }
inline void v2_viewport_bounds_139ef(uint8_t* s) { GameState g{s}; v2_viewport_bounds_139ef(g); }
inline void v2_scroll_spawn_up_13a14(uint8_t* s) { GameState g{s}; v2_scroll_spawn_up_13a14(g); }
inline void v2_scroll_spawn_down_13a34(uint8_t* s) { GameState g{s}; v2_scroll_spawn_down_13a34(g); }
inline void v2_scroll_spawn_right_13a54(uint8_t* s) { GameState g{s}; v2_scroll_spawn_right_13a54(g); }
inline void v2_scroll_spawn_left_13a74(uint8_t* s) { GameState g{s}; v2_scroll_spawn_left_13a74(g); }
inline void v2_scroll_step1_10704(uint8_t* s) { GameState g{s}; v2_scroll_step1_10704(g); }
inline void v2_scroll_step2_10753(uint8_t* s) { GameState g{s}; v2_scroll_step2_10753(g); }
inline void v2_camera_follow_1064b(uint8_t* s) { GameState g{s}; v2_camera_follow_1064b(g); }
inline void v2_scroll_tracker_16661(uint8_t* s) { GameState g{s}; v2_scroll_tracker_16661(g); }
