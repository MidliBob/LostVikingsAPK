// camera.cpp — the viewport: scroll limits, the camera's follow and scroll steps, what scrolls in.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "engine/camera.h"
#include "app/lvx.h"
#include "engine/fntest.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/objects.h"
#include "engine/video.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "v2_callcount.h"   // M1 call-parity (#65)
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_lvx.h"
#include "v2_obj_view.h"
#include "v2_ui.h"

// UX stage 9: the view height of the loaded level in px — 0xB0 (176, the
// orig VGA split) on every canonical level, 224 on an LVX_TALL224 variant.
// Set by v2_load_template; read by sub_113b0/113d8 and the sprite culling.
int v2_view_h_cur = 0xB0;
// UX stage 9, step 4 (wide screen): the view WIDTH of the loaded level in px —
// 0x140 (320, the VGA line) on every canonical level; with the WIDE option a
// level takes the option's width, never more than its map (min(W, map*16)) and
// never below 0x140. Every window the engine derives from viewport_x is a
// formula of it — proven by the three originals (SNES 256 / PC 320 / Genesis
// 320, docs2/WIDESCREEN_ANALYSIS.md §2): the spawn/despawn window
// -0x10 .. W+0x10 (SNES $CC9B: SBC #$10 / ADC #$0120; PC 0x160), the scroll
// bands W+0x10 (SNES $CCCC: ADC #$0110; PC 0x150), the camera dead zone
// W/2 +- 0x10 (SNES $856C: #$70/#$90; PC 0x90/0xB0), the camera start W/2
// (SNES $9ED3: #$80; PC 0xA0), the sprite culling W (SNES #$0100; PC 0x140),
// the scroll limit map - W. Set by sub_113b0 at level init from v2_view_w_opt.
int v2_view_w = 0x140;
int v2_view_w_opt = 0x140;   // the WIDE option (v2_ui): 0x140, 384 (16:10) or 426 (16:9) — 240 rows × the ratio, square pixels

// sub_113b0: init scroll limits from map dimensions (word_2AABC/word_2AABE = ds:0x25DC/0x25DE).
void v2_scroll_limits_113b0(uint8_t* s) {
    uint16_t width = v2gs(s).map_bp();   // word_2AABC (map width in tiles)
    // UX stage 9, step 4: the level's view width — the WIDE option's, clamped to
    // the map (a 20-tile scene room stays 320) and never below the VGA line.
#ifdef V2_ONLY
    v2_view_w_opt = v2_wide_view_width();   // the WIDE option (v2_ui); the verification builds stay at the 320 raster
    // V2_VIEW_W=<px>: force the view width (the deterministic wide canon runs a
    // HEADLESS+V2_ONLY binary — vikings_headless is the dual-run judge, which
    // stays 320 — with this set; tests/wide_canon.sh).
    { static int env_w = -2; if (env_w == -2) { const char* e = getenv("V2_VIEW_W"); env_w = e ? atoi(e) : -1; }
      if (env_w > 0) v2_view_w_opt = env_w; }
#endif
    v2_view_w = v2_view_w_opt;
    // UX stage 0/1 (LVX_CAMLOCK, looked up once for the pin below): a pinned
    // interlude scene IS the console's 320-px composition (the room beyond the
    // Genesis camera window is not part of the picture, and the map ends 80 px
    // past it) — it keeps the 320 frame at any WIDE setting; the presenter
    // centres a narrower frame (v2_present_frame: dst = the fitted PW x H).
    const V2LvxEntry* lx = v2_lvx_find(v2gs(s).level());
    const uint16_t fl = lx ? lx->flags : 0;
    if (fl & LVX_CAMLOCK) v2_view_w = 0x140;
    // 2026-10-07: every NON-INTERACTIVE slot keeps the 320 frame too — the mode word 0x8000
    // at this load (the intro chain of slots 0x2B..0x2F and the attract demo play a recorded
    // input stream, sub_12d72) and the PC's own scene slots 37..47 (logos, title, the story
    // cards, the finale). Their choreography was recorded against the 320 camera: with a
    // wider view the follow starts later (the dead zone is W/2 +- 16), the activation window
    // reaches W + 16 ahead and the in-viewport probes test W - 0x1F, so the same key stream
    // meets another world — on the intro's slot 0x2B at 426 px Erik is knocked down at
    // x = 664 by an object the 320 run has not activated yet, and the scene never scrolls past
    // 661 where the original reaches 1724. Interactive levels keep the WIDE width.
    if (v2gs(s).game_mode_ac() == 0x8000 || (v2gs(s).level() >= 37 && v2gs(s).level() < 48)) v2_view_w = 0x140;
    if (v2_view_w > (int)width * 16) v2_view_w = (int)width * 16;
    if (v2_view_w < 0x140) v2_view_w = 0x140;
    v2gs(s).clip_limit_x(width * 2);         // word_31648
    v2gs(s).scroll_limit_x(width * 16 - v2_view_w); // word_2AA84 (scroll X limit: map - W; 0x140 on a canonical level)
    uint16_t height = v2gs(s).map_height();   // word_2AABE (map height in tiles)
    v2gs(s).clip_limit_y(height * 2);        // word_3164A
    v2gs(s).scroll_limit_y(height * 16 - v2_view_h_cur); // word_2AA86 (scroll Y limit; 0xB0, or 224 on an LVX_TALL224 level)
    // UX stage 0/1 (LVX_CAMLOCK): full-screen scene slots pin the camera at
    // the trailer's (pin_x, pin_y) — v2_lvx_pin_camera parks it there right
    // after sub_113d8 and locks both axes; the limits collapse to the same
    // point so nothing can ever clamp the viewport elsewhere. Key = the
    // CURRENT level ([25AD]): by now the header unpack has already dropped
    // the scene's next-level byte into [25C9] (level_load) — measured live:
    // level_load=4 level=53 at this point on slot 53 — so that one is stale.
    // Only LVX slots carry the flag; canonical levels keep the orig limits.
    {
        if (fl & LVX_CAMLOCK) {
            v2gs(s).scroll_limit_x(lx->pin_x);
            v2gs(s).scroll_limit_y(lx->pin_y);
        }
        if (getenv("V2_LVX_TRACE"))
            fprintf(stderr, "LVX-TRACE scroll_limits: level=%u (level_load=%u) flags=%04X pin %u,%u map %ux%u view %d -> limits %u,%u\n",
                    v2gs(s).level(), v2gs(s).level_load(), fl, lx ? lx->pin_x : 0, lx ? lx->pin_y : 0,
                    width, height, v2_view_w, v2gs(s).scroll_limit_x(), v2gs(s).scroll_limit_y());
    }
    // jmp loc_16595: build row lookup table at ds:0x8F68 (256 entries).
    // ax = ds:0x25DC (from above), shl 1 = row stride in tilemap words.
    // ds:[0x8F68 + i*2] = i * stride for i=0..255.
    {
        uint16_t stride = v2gs(s).map_bp() * 2; // ax was already ds:0x25DC, shl 1
        uint16_t dx_val = 0;
        for (uint16_t i = 0; i < 0x100; i++) {
            v2gs(s).fs_row_off_tbl(i, dx_val);
            dx_val += stride;
        }
    }
}

// sub_113d8: init viewport + scroll from active viking position.
// Centers viewport on viking, clamps to scroll limits.
void v2_viewport_init_113d8(uint8_t* s) {
    uint16_t si = 0;
    if (v2gs(s).active_vk_sel_b() != 0) si = v2gs(s).active_viking(); // byte_2AA9A, word_288A2

    // X: center on viking, clamp to [0, scroll_X_limit]
    int16_t ax = ObjMem{s, si}.i16(OBJ_WORLD_X) - (int16_t)(v2_view_w / 2);   // 16-bit wrap (unit 46, div #21); W/2 = 0xA0 on a canonical level
    if (ax < 0) ax = 0;
    if (ax > (int16_t)v2gs(s).scroll_limit_x()) ax = (int16_t)v2gs(s).scroll_limit_x();
    v2gs(s).viewport_x((uint16_t)ax);   // word_28524 (viewport X)
    v2gs(s).saved_vp_x((uint16_t)ax);   // word_2AA5B
    uint16_t scroll_x = (uint16_t)ax >> 3;
    v2gs(s).scroll_col(scroll_x);        // word_2AA5F
    v2gs(s).scroll_disp_x(scroll_x);        // word_317CF
    v2gs(s).scroll_disp_x2(scroll_x >> 1);   // word_317D3

    // Y: center on viking, clamp to [0, scroll_Y_limit]
    ax = ObjMem{s, si}.i16(OBJ_WORLD_Y) - (int16_t)(v2_view_h_cur / 2);   // 16-bit wrap (0x58 = half the 0xB0 view; 112 on an LVX_TALL224 level)
    if (ax < 0) ax = 0;
    if (ax > (int16_t)v2gs(s).scroll_limit_y()) ax = (int16_t)v2gs(s).scroll_limit_y();
    v2gs(s).viewport_y((uint16_t)ax);   // word_28526 (viewport Y)
    v2gs(s).saved_vp_y((uint16_t)ax);   // word_2AA5D
    uint16_t scroll_y = (uint16_t)ax >> 3;
    v2gs(s).scroll_row(scroll_y);        // word_2AA61
    v2gs(s).scroll_disp_y(scroll_y);        // word_317D1
    v2gs(s).scroll_disp_y2(scroll_y >> 1);   // word_317D5
}

// sub_173c7: build FS (render tilemap) from ES (game tilemap) + GS (tile graphics).
// For chunk/intro levels (flag 0x42): clear FS.
// For tile levels: nested loop height × width, copies tile data to FS with VGA page layout.
// Also copies GS row data to DS at ds:0x2E65 offset.
void v2_scroll_init_173c7(uint8_t* s) {
    if (v2gs(s).level_flags_b() & 0x42) {
        // loc_1744f: chunk/intro level — clear FS segment
        // es = fs = ds:0x2E69, clear 0x3020 dwords = 0xC080 bytes
        memset(v2_vm_shadow_fs, 0, 0x3020 * 4);
        v2_fs_shadow_valid = true;
        return;
    }
    // Normal tile level: build FS from ES (tilemap) + GS (tile masks)
    uint16_t cols = v2gs(s).map_bp();  // map width in tiles
    printf("V2-173C7: cols=%d rows=%d bp=%d flag=%02X\n", cols, v2gs(s).map_height(), cols*4, v2gs(s).level_flags_b());
    uint16_t rows = v2gs(s).map_height();  // map height in tiles
    uint16_t bp = cols * 4;  // FS row stride (4 bytes per tile in FS)
    uint8_t* es = v2_vm_shadow_tilemap;       // tilemap (ES = ds:0x2E63)
    uint8_t* fs = v2_vm_shadow_fs;            // render tilemap (FS = ds:0x2E69)
    uint8_t* gs = v2_vm_shadow_gs_tiledata;   // tile data (GS = ds:0x2E5D, NOT ds:0x2E61!)
    uint16_t bx = 0;  // offset in tilemap
    uint16_t di = 0;  // offset in FS
    uint16_t row_counter = rows;
    while (row_counter > 0) {
        uint16_t col_counter = cols;
        while (col_counter > 0) {
            // Read tile index from tilemap, mask to 10 bits, multiply by 8
            uint16_t si = *(uint16_t*)(es + bx) & 0x3FF;
            si <<= 3;  // 8 bytes per GS entry
            // Copy 4 words from GS to FS (2 rows × 2 words)
            *(uint16_t*)(fs + di)     = *(uint16_t*)(gs + si);
            *(uint16_t*)(fs + di + 2) = *(uint16_t*)(gs + si + 2);
            *(uint16_t*)(fs + (uint16_t)(bp + di))     = *(uint16_t*)(gs + si + 4);
            *(uint16_t*)(fs + (uint16_t)(bp + di + 2)) = *(uint16_t*)(gs + si + 6);
            bx += 2;
            di += 4;
            col_counter--;
        }
        // Next row pair: di += bp (second half of row)
        di += bp;
        row_counter--;
    }
    v2_fs_shadow_valid = true;
    // GS→ES copy: rep movsw, cx=0x78 (240 bytes)
    // Source: GS (ds:0x2E5D) at offset 0
    // Dest: ES (tilemap ds:0x2E63) at offset ds:0x2E65 (= decompressed tilemap size)
    uint16_t di_dest = v2gs(s).decomp_di_end();
    fprintf(stderr, "V2-173C7-GSCOPY: di_dest=%04X (0x78 words → %04X..%04X)\n",
            di_dest, di_dest, di_dest + 0x78*2);
    for (uint16_t i = 0; i < 0x78; i++) {
        *(uint16_t*)(es + di_dest + i * 2) = *(uint16_t*)(gs + i * 2);
    }
    // (HW watchpoint moved to seg000.cpp right after orig chunk decompress —
    //  catches writers that fire BEFORE v2_scroll_init_173c7.)
}

// sub_1673c (seg000 eips 0x673c..0x6774): tile-scroll spawn tracker.
// Axis 1: [257F]>>1 vs [92F3] — JL: track+CALL 13a14, JG: track+CALL 13a34.
// Axis 2: [2581]>>1 vs [92F5] — JZ: RETN, JL: track+JMP 13a74, JG: track+JMP 13a54.
void v2_scroll_spawn_tracker_1673c(uint8_t* s) {
    uint16_t scroll_y = v2gs(s).scroll_col() >> 1;         // 0x673c/0x673f
    uint16_t track_y = v2gs(s).scroll_disp_x2();           // 0x6741 bx=[92F3]
    if (scroll_y != track_y) {                                        // 0x6747 JZ
        v2gs(s).scroll_disp_x2(scroll_y);               // 0x674b / 0x6753
        if ((int16_t)scroll_y < (int16_t)track_y) {                   // 0x6749 JG
            v2_scroll_spawn_up_13a14(s);       // 0x674e CALL sub_13A14
        } else {
            v2_scroll_spawn_down_13a34(s);     // 0x6756 CALL sub_13A34
        }
    }
    uint16_t scroll_x = v2gs(s).scroll_row() >> 1;         // 0x6759/0x675c
    uint16_t track_x = v2gs(s).scroll_disp_y2();           // 0x675e bx=[92F5]
    if (scroll_x != track_x) {                                        // 0x6764 JZ -> RETN
        v2gs(s).scroll_disp_y2(scroll_x);               // 0x6768 / 0x676e
        if ((int16_t)scroll_x < (int16_t)track_x) {                   // 0x6766 JG
            v2_scroll_spawn_left_13a74(s);     // 0x676b JMP loc_13A74
        } else {
            v2_scroll_spawn_right_13a54(s);    // 0x6771 JMP loc_13A54
        }
    }
}

// sub_139ef (seg000 eips 0x39ef..0x3a0d): full viewport spawn bounds.
// ds:34/36 = vp_x-0x10 .. +0x160; ds:38/3A = vp_y-0x10 .. +0xD0.
void v2_viewport_bounds_139ef(uint8_t* s) {
    uint16_t ax = v2gs(s).viewport_x() - 0x10;   // 0x39ef/0x39f2
    v2gs(s).scratch_34(ax);                   // 0x39f5
    ax += (uint16_t)(v2_view_w + 0x20);                     // 0x39f8 (0x160 = W + 0x20)
    v2gs(s).scratch_36(ax);                   // 0x39fb
    ax = v2gs(s).viewport_y() - 0x10;            // 0x39fe/0x3a01
    v2gs(s).scratch_38(ax);                   // 0x3a04
    ax += 0xD0;                                             // 0x3a07
    v2gs(s).scratch_3a(ax);                   // 0x3a0a
}

// sub_13a14 (eips 0x3a14..0x3a32): scroll-up spawn band (thin Y strip above
// the viewport: ds:34/36 = vp_x-0x10 .. +0x20; ds:38/3A = vp_y-0x10 .. +0xD0),
// then the loc_13a94 clamp+spawn scan.
void v2_scroll_spawn_up_13a14(uint8_t* s) {
    uint16_t ax = v2gs(s).viewport_x() - 0x10;   // 0x3a14/0x3a17
    v2gs(s).scratch_34(ax);                   // 0x3a1a
    ax += 0x20;                                             // 0x3a1d
    v2gs(s).scratch_36(ax);                   // 0x3a20
    ax = v2gs(s).viewport_y() - 0x10;            // 0x3a23/0x3a26
    v2gs(s).scratch_38(ax);                   // 0x3a29
    ax += 0xD0;                                             // 0x3a2c
    v2gs(s).scratch_3a(ax);                   // 0x3a2f
    v2_spawn_bounds_scan_13a94(s);                          // 0x3a32 JMP loc_13a94
}

// sub_13a34 (eips 0x3a34..0x3a52): scroll-down spawn band
// (ds:36 = vp_x+0x150; ds:34 = that-0x20; ds:38/3A = vp_y-0x10 .. +0xD0).
void v2_scroll_spawn_down_13a34(uint8_t* s) {
    uint16_t ax = v2gs(s).viewport_x() + (uint16_t)(v2_view_w + 0x10);  // 0x3a34/0x3a37 (0x150 = W + 0x10)
    v2gs(s).scratch_36(ax);                   // 0x3a3a
    ax -= 0x20;                                             // 0x3a3d
    v2gs(s).scratch_34(ax);                   // 0x3a40
    ax = v2gs(s).viewport_y() - 0x10;            // 0x3a43/0x3a46
    v2gs(s).scratch_38(ax);                   // 0x3a49
    ax += 0xD0;                                             // 0x3a4c
    v2gs(s).scratch_3a(ax);                   // 0x3a4f
    v2_spawn_bounds_scan_13a94(s);                          // 0x3a52 JMP loc_13a94
}

// loc_13a54 (eips 0x3a54..0x3a72): scroll-right spawn band (JMP-tail of
// sub_1673c; ds:3A = vp_y+0xC0; ds:38 = that-0x20; ds:34/36 = vp_x-0x10..+0x160).
void v2_scroll_spawn_right_13a54(uint8_t* s) {
    uint16_t ax = v2gs(s).viewport_y() + 0xC0;   // 0x3a54/0x3a57
    v2gs(s).scratch_3a(ax);                   // 0x3a5a
    ax -= 0x20;                                             // 0x3a5d
    v2gs(s).scratch_38(ax);                   // 0x3a60
    ax = v2gs(s).viewport_x() - 0x10;            // 0x3a63/0x3a66
    v2gs(s).scratch_34(ax);                   // 0x3a69
    ax += (uint16_t)(v2_view_w + 0x20);                     // 0x3a6c (0x160 = W + 0x20)
    v2gs(s).scratch_36(ax);                   // 0x3a6f
    v2_spawn_bounds_scan_13a94(s);                          // 0x3a72 JMP loc_13a94
}

// loc_13a74 (eips 0x3a74..0x3a92): scroll-left spawn band (JMP-tail of
// sub_1673c; ds:38/3A = vp_y-0x10..+0x20; ds:34/36 = vp_x-0x10..+0x160).
void v2_scroll_spawn_left_13a74(uint8_t* s) {
    uint16_t ax = v2gs(s).viewport_y() - 0x10;   // 0x3a74/0x3a77
    v2gs(s).scratch_38(ax);                   // 0x3a7a
    ax += 0x20;                                             // 0x3a7d
    v2gs(s).scratch_3a(ax);                   // 0x3a80
    ax = v2gs(s).viewport_x() - 0x10;            // 0x3a83/0x3a86
    v2gs(s).scratch_34(ax);                   // 0x3a89
    ax += (uint16_t)(v2_view_w + 0x20);                     // 0x3a8c (0x160 = W + 0x20)
    v2gs(s).scratch_36(ax);                   // 0x3a8f
    v2_spawn_bounds_scan_13a94(s);                          // 0x3a92 jmp $+2 -> loc_13a94
}

// Viewport movers — called from v2_game_loop_post_vm (sub_1064b camera follow)
static void v2_scroll_left_17496(uint8_t* s, int16_t si_speed) {
    // Scroll left: ds:0x44 = max(ds:0x44 - si_speed, 0)
    if (v2gs(s).scroll_lock_x()) return; // lock flag
    int16_t ax = (int16_t)v2gs(s).viewport_x();
    ax -= si_speed;
    if (ax < 0) ax = 0;
    int16_t dx = (int16_t)v2gs(s).viewport_x() - ax;
    v2gs(s).viewport_x((uint16_t)ax);
    v2gs(s).scroll_col((uint16_t)ax >> 3);
    v2gs(s).scroll_delta_x((uint16_t)dx);
}

static void v2_scroll_right_1746c(uint8_t* s, int16_t si_speed) {
    // Scroll right: ds:0x44 = min(ds:0x44 + si_speed, ds:0x25A4)
    if (v2gs(s).scroll_lock_x()) return;
    int16_t ax = (int16_t)v2gs(s).viewport_x();
    ax += si_speed;
    uint16_t limit = v2gs(s).scroll_limit_x();
    if ((uint16_t)ax >= limit) ax = (int16_t)limit;
    int16_t dx = ax - (int16_t)v2gs(s).viewport_x();
    v2gs(s).viewport_x((uint16_t)ax);
    v2gs(s).scroll_col((uint16_t)ax >> 3);
    v2gs(s).scroll_delta_x((uint16_t)dx);
}

static void v2_scroll_up_174e9(uint8_t* s, int16_t si_speed) {
    // Scroll up: ds:0x46 = max(ds:0x46 - si_speed, 0)
    if (v2gs(s).scroll_lock_y()) return;
    int16_t ax = (int16_t)v2gs(s).viewport_y();
    ax -= si_speed;
    if (ax < 0) ax = 0;
    int16_t dx = (int16_t)v2gs(s).viewport_y() - ax;
    v2gs(s).viewport_y((uint16_t)ax);
    v2gs(s).scroll_row((uint16_t)ax >> 3);
    v2gs(s).scroll_delta_y((uint16_t)dx);
}

static void v2_scroll_down_174bf(uint8_t* s, int16_t si_speed) {
    // Scroll down: ds:0x46 = min(ds:0x46 + si_speed, ds:0x25A6)
    if (v2gs(s).scroll_lock_y()) return;
    int16_t ax = (int16_t)v2gs(s).viewport_y();
    ax += si_speed;
    uint16_t limit = v2gs(s).scroll_limit_y();
    if ((uint16_t)ax >= limit) ax = (int16_t)limit;
    int16_t dx = ax - (int16_t)v2gs(s).viewport_y();
    v2gs(s).viewport_y((uint16_t)ax);
    v2gs(s).scroll_row((uint16_t)ax >> 3);
    v2gs(s).scroll_delta_y((uint16_t)dx);
}

// sub_10704 / sub_10753 (orig eips 0x704-0x752 / 0x753-0x7A1): apply the
// pending per-axis scroll amounts through a speed table. X: 0x3D8 (left) wins
// over 0x3DA (right); Y: 0x3DE (up) wins over 0x3DC (down). Speed lookup =
// ds:[amount*2 + table] (0x2B82 for sub_10704, 0x2B80 for sub_10753).
// Consolidated from three inline lambda copies (sub_115d2 zone x2 call sites,
// POST_FLIP1 zone, POST_FLIP2 zone); covered by FNSELFTEST.
static void v2_scroll_apply(uint8_t* s, uint16_t table_off) {
    uint16_t v = v2gs(s).scroll_amt_left();
    if (v != 0) v2_scroll_left_17496(s, *(int16_t*)(s + (uint16_t)(v * 2 + table_off)));
    else {
        v = v2gs(s).scroll_amt_right();
        if (v != 0) v2_scroll_right_1746c(s, *(int16_t*)(s + (uint16_t)(v * 2 + table_off)));
    }
    v = v2gs(s).scroll_amt_up();
    if (v != 0) v2_scroll_up_174e9(s, *(int16_t*)(s + (uint16_t)(v * 2 + table_off)));
    else {
        v = v2gs(s).scroll_amt_down();
        if (v != 0) v2_scroll_down_174bf(s, *(int16_t*)(s + (uint16_t)(v * 2 + table_off)));
    }
}
void v2_scroll_step1_10704(uint8_t* s) { v2_scroll_apply(s, DS_SCROLL_STEP1_TBL); }
void v2_scroll_step2_10753(uint8_t* s) { v2_scroll_apply(s, DS_SCROLL_STEP2_TBL); }

// sub_1064b (orig eips 0x64B-0x702): camera follow — compute per-axis scroll
// amounts toward the active viking and move the viewport via the speed table
// at ds:0x2B84.
// FLAG MODEL (same class FNSELFTEST caught in sub_13c0c): every branch here
// is ADD/SUB (16-bit wrap, flags dropped) then SUB + JLE — i.e. the SIGNED
// COMPARE of the last SUB's OPERANDS, while the stored amount is the wrapped
// difference itself. The old code compared the sign of the difference, which
// diverges when the subtraction overflows.
void v2_camera_follow_1064b(uint8_t* s) {
    v2gs(s).scroll_delta_x(0); // word_2882E
    v2gs(s).scroll_delta_y(0); // word_28830
    v2gs(s).scroll_amt_left(0); // word_288B8
    v2gs(s).scroll_amt_right(0); // word_288BA
    v2gs(s).scroll_amt_up(0); // word_288BE
    v2gs(s).scroll_amt_down(0); // word_288BC

    uint16_t di = v2gs(s).active_viking(); // active viking

    // X (orig eips 0x66F-0x6B8)
    {
        uint16_t sum = (uint16_t)(v2gs(s).viewport_x() + (v2_view_w / 2 - 0x10));   // the dead zone's left edge: W/2 - 0x10 = 0x90
        uint16_t obj = ObjMem{s, di}.u16(OBJ_WORLD_X);
        if ((int16_t)sum > (int16_t)obj) {                 // JLE not taken
            uint16_t amt = (uint16_t)(sum - obj);          // wrapped SUB value
            if ((int16_t)amt >= (int16_t)0x10) amt = 0x10; // CMP si,10h; JL
            v2gs(s).scroll_amt_left(amt);
            v2_scroll_left_17496(s, *(int16_t*)(s + (uint16_t)(amt * 2 + DS_SCROLL_AMT_TBL)));
        } else {                                           // loc_10698
            uint16_t diff = (uint16_t)(obj - v2gs(s).viewport_x());
            if ((int16_t)diff > (int16_t)(v2_view_w / 2 + 0x10)) {           // SUB si,0B0h; JLE — the right edge W/2 + 0x10 = 0xB0
                uint16_t amt = (uint16_t)(diff - (v2_view_w / 2 + 0x10));
                if ((int16_t)amt >= (int16_t)0x10) amt = 0x10;
                v2gs(s).scroll_amt_right(amt);
                v2_scroll_right_1746c(s, *(int16_t*)(s + (uint16_t)(amt * 2 + DS_SCROLL_AMT_TBL)));
            }
        }
    }
    // Y (orig eips 0x6BB-0x702; up/down are tail-jumps into the movers)
    {
        uint16_t sum = (uint16_t)(v2gs(s).viewport_y() + 0x50);
        uint16_t obj = ObjMem{s, di}.u16(OBJ_WORLD_Y);
        if ((int16_t)sum > (int16_t)obj) {
            uint16_t amt = (uint16_t)(sum - obj);
            if ((int16_t)amt >= (int16_t)0x10) amt = 0x10;
            v2gs(s).scroll_amt_up(amt);
            v2_scroll_up_174e9(s, *(int16_t*)(s + (uint16_t)(amt * 2 + DS_SCROLL_AMT_TBL)));
        } else {
            uint16_t diff = (uint16_t)(obj - v2gs(s).viewport_y());
            if ((int16_t)diff > (int16_t)0x60) {
                uint16_t amt = (uint16_t)(diff - 0x60);
                if ((int16_t)amt >= (int16_t)0x10) amt = 0x10;
                v2gs(s).scroll_amt_down(amt);
                v2_scroll_down_174bf(s, *(int16_t*)(s + (uint16_t)(amt * 2 + DS_SCROLL_AMT_TBL)));
            }
        }
    }
}

// sub_16661 (eips 0x6661..0x66e7): scroll-change tile bands + sprite dirty
// marks. Axis 1: [257F] vs [92EF] — JL: 16e75+166e8, JG: 16f5f+16710.
// Axis 2: [2581] vs [92F1] — JZ: RETN, JL: 17049+loc_16694, JG: 170b9+loc_166bc.
void v2_scroll_tracker_16661(uint8_t* shadow) {
    v2_cc_v2_hit(14);   // M1 call-parity CC_16661 (#65)
    uint16_t ax_y = v2gs(shadow).scroll_col();             // 0x6661
    uint16_t cx_y = v2gs(shadow).scroll_disp_x();          // 0x6664
    if (ax_y != cx_y) {                                               // 0x666a JZ
        if ((int16_t)ax_y < (int16_t)cx_y) {                          // 0x666c JG
            if (getenv("V2_VGAPARITY")) { static int _c=0; if(_c<200){_c++; fprintf(stderr, "V16E75 f%d\n", v2_dbg_pre_vm_iter);} }
            v2_vga_scroll_col_left_16e75(shadow);      // 0x666e CALL sub_16E75
            v2_mark_dirty_left_166e8(shadow);          // 0x6671 CALL sub_166E8
        } else {
            if (getenv("V2_VGAPARITY")) { static int _c=0; if(_c<200){_c++; fprintf(stderr, "V16F5F f%d\n", v2_dbg_pre_vm_iter);} }
            v2_vga_scroll_col_right_16f5f(shadow);     // 0x6676 CALL sub_16F5F
            v2_mark_dirty_right_16710(shadow);         // 0x6679 CALL sub_16710
        }
    }
    uint16_t ax_x = v2gs(shadow).scroll_row();             // loc_1667c
    uint16_t cx_x = v2gs(shadow).scroll_disp_y();          // 0x667f
    if (ax_x != cx_x) {                                               // 0x6685 JZ -> RETN
        if ((int16_t)ax_x < (int16_t)cx_x) {                          // 0x6687 JG
            if (getenv("V2_VGAPARITY")) { static int _c=0; if(_c<200){_c++; fprintf(stderr, "V17049 f%d\n", v2_dbg_pre_vm_iter);} }
            v2_vga_scroll_row_top_17049(shadow);       // 0x6689 CALL sub_17049
            v2_mark_dirty_top_16694(shadow);           // loc_16694 tail
        } else {
            if (getenv("V2_VGAPARITY")) { static int _c=0; if(_c<200){_c++; fprintf(stderr, "V170B9 f%d\n", v2_dbg_pre_vm_iter);} }
            v2_vga_scroll_row_bottom_170b9(shadow);    // 0x668e CALL sub_170B9
            v2_mark_dirty_bottom_166bc(shadow);        // loc_166bc tail
        }
    }
}
// Camera/scroll cluster (functions defined near v2_camera_follow_1064b above).
void v2_fntest_call_sub_1064b(uint8_t* test_shadow) {
    v2_camera_follow_1064b(test_shadow);
}
void v2_fntest_call_sub_10704(uint8_t* test_shadow) {
    v2_scroll_step1_10704(test_shadow);
}
void v2_fntest_call_sub_10753(uint8_t* test_shadow) {
    v2_scroll_step2_10753(test_shadow);
}
void v2_fntest_call_sub_17496(uint8_t* test_shadow, uint16_t si_speed) {
    v2_scroll_left_17496(test_shadow, (int16_t)si_speed);
}
void v2_fntest_call_sub_1746c(uint8_t* test_shadow, uint16_t si_speed) {
    v2_scroll_right_1746c(test_shadow, (int16_t)si_speed);
}
// Unit 66 (sub_173c7 FS builder): shadow-zone helpers.
void v2_fntest_call_sub_173c7(uint8_t* test_shadow) { v2_scroll_init_173c7(test_shadow); }
// Units 128-130: sub_139ef (viewport bounds leaf) / sub_13a14 / sub_13a34
// (scroll-band spawn scans).
void v2_fntest_call_sub_139ef(uint8_t* test_shadow) {
    v2_viewport_bounds_139ef(test_shadow);
}
void v2_fntest_call_sub_13a14(uint8_t* test_shadow) {
    v2_scroll_spawn_up_13a14(test_shadow);
}
void v2_fntest_call_sub_13a34(uint8_t* test_shadow) {
    v2_scroll_spawn_down_13a34(test_shadow);
}
// Units 149-150: sub_16661 (scroll tracker aggregate), sub_1673c (spawn tracker aggregate). (Units 147-148,
// the sprite dirty marks, are in engine/video.cpp.)
void v2_fntest_call_sub_16661(uint8_t* test_shadow) {
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;   // band tilegfx resolve
    v2_scroll_tracker_16661(test_shadow);
    v2_replay_verify_active = saved_rv;
    v2_vm_acc_base = saved_acc;
}
void v2_fntest_call_sub_1673c(uint8_t* test_shadow) {
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;   // 13809 template resolve
    v2_scroll_spawn_tracker_1673c(test_shadow);
    v2_replay_verify_active = saved_rv;
    v2_vm_acc_base = saved_acc;
}
void v2_fntest_call_sub_113b0(uint8_t* test_shadow) { v2_scroll_limits_113b0(test_shadow); }
void v2_fntest_call_sub_113d8(uint8_t* test_shadow) { v2_viewport_init_113d8(test_shadow); }
