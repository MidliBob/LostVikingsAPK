// compose.h — what compose.cpp gives the other modules: the presenter's composition. The game thread publishes
// a snapshot at every page flip; the presenter composes every frame it shows from the newest snapshots.
#pragma once
#include <cstdint>
#include <SDL2/SDL.h>
#include "v2_render_funcs.h"   // V2DisplayBadge, the display list

void v2_smooth_capture(void);                 // game thread, at the page flip
// (the presenter's frame comes from v2_present_compose below since 2026-09-15; v2_smooth_render is gone)
bool v2_smooth_effective(void);               // the presenter is interpolating between the sub-frames right now (menu)
uint32_t v2_smooth_subframe_seq(void);        // distinct sub-frames flipped so far (STATS)
uint64_t v2_smooth_last_flip_ticks(void);     // SDL_GetPerformanceCounter at the newest flip
extern float v2_smooth_last_t;                // debug: fraction of the last interpolated frame
// debug: why the presenter showed what it showed — 0 = a frame was composed, 2 = no snapshot yet; the frame dumps
// carry it in their file names (sm = the presenter composed the frame itself, tick<reason> = it showed the flip)
extern int v2_smooth_last_reason;

// The presenter as the game build's ONLY renderer (2026-09-15, V2_ONLY): the game thread
// publishes a snapshot at every flip (compose.cpp) and paints no pixels; the presenter
// composes every frame it shows from the two newest snapshots. The frame handed back: the
// map rows (w x 240 indexed; rows 176.. meaningful on a full-screen scene), and either the
// HUD band art (320 x 64) with the co-op badges or the row count of a full-screen scene.
struct V2PresentFrame {
    const uint8_t* map;              // w x 240 indexed pixels (the presenter's own buffer)
    int w;                           // the frame's width / row stride
    int rows;                        // 0 = HUD layout (176 map rows + the band), else 200 / 224 map rows shown
    const uint8_t* hud;              // 320 x 64 indexed HUD art (HUD layout only)
    const V2DisplayBadge* badges;    // the 3 co-op badges (HUD layout only)
    bool smooth;                     // an interpolation between the two newest flips
    const struct V2PresentLayers* layers;   // sub-pixel presentation: a tile frame as layers (then `map` is nullptr unless the selftest asked for both)
};
bool v2_present_compose(V2PresentFrame* out);   // false: no snapshot captured yet (paint black)

// Sub-pixel presentation (2026-09-15, SUBPIXEL < OFF | ON >): a tile frame composed as 1x LAYERS
// the presenter draws on the GPU into a k x render target (presenter.cpp) — k = the window's
// integer scale (as FILTER SHARP pre-scales), the art of every layer scaled by k (nearest: a game
// pixel is a k x k block), every layer placed at a device pixel, i.e. at 1/k of a game pixel: the
// background at the exact camera's fraction, each display-list command at its own 1/k position.
// The interpolation under SMOOTH then moves in 1/k steps; at t = 1 every position is whole and
// the picture is the flat frame scaled by k, pixel for pixel (the stand V2_KX_SELFTEST). The
// passes are the flat frame's (v2_render_funcs.cpp under the thread-local overrides), only split
// by what moves separately: the background (the tile pass with the parallax beneath and the
// background-VGA readout, one tile of margin right and below), each command alone in a bitmap of
// its extent with a coverage plane (v2_raster_cmd_bitmap), the priority layer of a parallax
// level (the console layer's priority-1 cells and the map's flagged tiles over the sprites,
// v2_draw_flagged_tiles), the text plane and the CJK overlay (screen-anchored, no shift).
struct V2PresentLayer {
    const uint8_t* px;    // 1x indexed pixels, `stride` bytes per row (nullptr: no layer)
    const uint8_t* cov;   // coverage per pixel (nullptr: opaque)
    int w, h, stride;
    int dx, dy;           // the layer's top-left in device pixels of the k x target
    int clip = 0;         // 0: the frame's clip; 1: inside the engine's window (V2PresentLayers::win) only; 2: outside it only
};
struct V2PresentLayers {
    int k;                // the integer scale (0: not composed — a chunk screen, the flat path)
    int w;                // the frame's width in game pixels (the canvas is w x 240)
    int rows;             // 0 = HUD layout (176 map rows + the band), else 200 / 224 map rows shown
    int map_h;            // the map rows shown: 176 / 200 / 224 (the world layers' clip)
    int clip_h;           // the sprite / text clip: 176 / 187 / 224 (v2_draw_tiles' v2_clip_h)
    V2PresentLayer par0;  // a parallax level: the layer under the tiles, composed for the presentation camera (px nullptr otherwise)
    V2PresentLayer bg;    // the tile layer around the logical camera (opaque; coverage over par0 on a parallax level), placed by the presentation camera
    V2PresentLayer par1;  // a parallax level: its priority-1 cells over the sprites, coverage (px nullptr otherwise)
    V2PresentLayer prio;  // the map's flagged tiles over the sprites (a parallax level; px nullptr otherwise), placed as bg
    int n_cmd;            // the display list's commands as bitmaps, in draw order (the page's records, and the strip sprites among them — the engine's pages.frame_strip)
    const V2PresentLayer* cmd;
    int prio_after;       // the commands [0, prio_after) go under the priority layer, the rest over it (= n_cmd without one)
    SDL_Rect win;         // the engine's window (the flip's camera, W x clip_h) in device pixels of the target — the clip of the records (clip 1) and of the strip sprites (clip 2)
    V2PresentLayer ui;    // the text plane's cells (when they are not page commands) and the CJK overlay, at (0, 0)
    const uint8_t* hud;   // 320 x 64 HUD art (HUD layout only)
    const V2DisplayBadge* badges;
};

// MOTION < ORIGINAL | EXACT > (2026-09-15, compose.cpp): the exact trajectories of the objects'
// sprites in the presentation. The engine keeps an object's position as a 16.8 number — the whole
// OBJ_WORLD_X and the fraction byte OBJ_FRAC_X (P = W + F / 256, two's complement across the pair;
// sub_1386b adds the 8.8 velocity once per game frame after saving OBJ_X_PREV = the previous
// whole position; the collision snaps clear F) — and moves the sub-sprites, which are what the
// display list draws, towards the new whole position in three whole-pixel steps, one per render
// (sub_12fc6 / 12fcb / 12fd0: t0(d), t1(d), t2(d) of d = W - X_PREV, summing to d; 8 -> 3, 3, 2;
// 1 -> 1, 0, 0). EXACT replaces those steps by the exact trajectory: at sub-frame r of a frame a
// sprite's position is the engine's plus F_prev / 256 + r v / 3 - sum of the steps applied so far,
// v = d + (F - F_prev) / 256 — a straight line from P(n-1) to P(n) sampled at the thirds, and at
// r = 3 exactly P(n) + the sprite's offset. F_prev (the previous frame's fraction, which the engine
// does not keep) comes from the presenter's per-object history; where the chain breaks (a spawn, a
// teleport, a snap) the fraction is taken as unchanged. The exact positions are the endpoints of the
// SMOOTH interpolation and the 1/k positions of SUBPIXEL; the flat frame rounds them. The game
// state, the flip dump (the oracle against the test build) and the canon are untouched; the camera
// keeps the engine's steps until the presentation camera (the next step).
// (The engine's side of it: v2_flip_subframe, engine/loop.h, and v2_subsprite_delta_fn, engine/objects.h.)

// CAMERA < ORIGINAL | SMOOTH > (2026-09-15, compose.cpp): the presenter's own camera. The engine
// (sub_1064b, once per frame) keeps the active viking in a dead zone — x in [vp + W/2 - 16, vp +
// W/2 + 16], y in [vp + 0x50, vp + 0x60] — moving the viewport by the overshoot (at most 16)
// through a speed table, in three parts per frame (the mover at once, step 1 before render2's
// flip, step 2 before render3's: 8 -> 3, 3, 2), clamped to [0, the scroll limit], not under the
// scroll lock. SMOOTH: the exact logical camera L is the line from the previous frame's end to
// this frame's end (reconstructed from the flip's viewport and the pending table steps) sampled
// at the sub-frames; the presentation camera P approaches its target exponentially (100 ms) at
// the display's rate — x: the viking's exact position centred, led by its velocity; y: L — and is
// kept on a leash around L: 32 px by x (the engine holds a running viking at the dead zone's far
// edge plus its speed, so the centred camera stands 16 + v, at most 24, ahead of L — the leash
// stays slack at any speed and binds only during the engine's own pans, where P follows L
// smoothly), 8 by y (the dead zone's half-width; the target is L there), inside the level's
// limits; a jump of L (a level load) resets P. The logical camera,
// the spawn windows, the scripts, the canon and the flip dump keep the engine's camera; SMOOTH
// needs SUBPIXEL (the flat frame has no layers to place).
// the flip dump's frame (game thread): the newest snapshot composed at t = 1 into the caller's buffers
bool v2_flip_frame_for_dump(uint8_t* map, uint8_t* hud, V2DisplayBadge* badges, int* w, int* rows);
// the HUD band as presented: the 320-px art centred on a wide frame, the stone wall mirrored
// outward on both wings, the co-op badges on the portraits (64 rows from dst, stride `stride`)
void v2_layout_hud_band(uint8_t* dst, int stride, int FW, const uint8_t* hud320, const V2DisplayBadge* badges);
