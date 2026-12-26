// lvx.cpp — the LVX trailer: the extra level slots, the scenes and their flags.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "app/log.h"
#include "app/lvx.h"
#include "debug/vars.h"
#include "engine/camera.h"
#include "engine/engine.h"
#include "engine/fntest.h"
#include "engine/level.h"
#include "engine/memory.h"
#include "v2_gamestate.h"
#include "v2_lvx.h"
#include "v2_render_funcs.h"

// UX plan stage 0: LVX trailer flags (LVX_FULLSCREEN .. LVX_TALL224) — v2_lvx.h,
// shared with the presenter (the LVX loader is below; the scroll-limit mirror of
// engine/camera.cpp reads them).

// UX stage 1 (LVX_CAMLOCK): park the camera of a full-screen scene slot at
// the trailer's (pin_x, pin_y) and lock both scroll axes. The Genesis scene
// camera is static (the DE video shows no camera motion through any of the
// five scenes; the BAC states 30 s in give the exact HScroll/VSRAM values,
// tools/assets/bac_state.py). The scene map carries EXT_L room columns left
// of the screen (the off-screen part of the platform the SMD scene spawns
// the trio on) and, where the camera sits at a half-quad offset (Preh
// 132,120 / Wacky 144,216), pin padding so the room quads stay 16-aligned
// with their type bits; the viewport parks at (pin_x, pin_y) = exactly the
// screen's top-left in map px (genesis_scene.py layout()). Field set =
// exactly what sub_113d8 writes per axis (viewport, saved viewport, scroll
// col/row, the two display scroll copies); the locks are word_28874/6 —
// the early return of the four movers (17496/1746c/174e9/174bf) and of the
// VM scroll op — which sub_11080 clears at the top of every level load,
// i.e. before this runs. Canonical levels: no LVX record, nothing happens.
void v2_lvx_pin_camera(GameState& g) {
    const V2LvxEntry* lx = v2_lvx_find(g.level());
    const uint16_t fl = lx ? lx->flags : 0;
    if (!(fl & LVX_CAMLOCK)) return;
    const uint16_t px = lx->pin_x, py = lx->pin_y;
    g.viewport_x(px);            // word_28524
    g.saved_vp_x(px);            // word_2AA5B
    g.scroll_col(px >> 3);       // word_2AA5F
    g.scroll_disp_x(px >> 3);    // word_317CF
    g.scroll_disp_x2(px >> 4);   // word_317D3 (= scroll_col >> 1)
    g.viewport_y(py);            // word_28526
    g.saved_vp_y(py);            // word_2AA5D
    g.scroll_row(py >> 3);       // word_2AA61
    g.scroll_disp_y(py >> 3);    // word_317D1
    g.scroll_disp_y2(py >> 4);   // word_317D5
    g.scroll_lock_x(1);          // word_28874
    g.scroll_lock_y(1);          // word_28876
    if (dbg::is_set("V2_LVX_TRACE"))
        v2_log(Log::Content, "LVX-TRACE pin_camera: level=%u flags=%04X -> viewport (%u,%u), scroll locked\n",
                g.level(), fl, px, py);
}
namespace {
uint32_t v2_tmpl_fnv1a(const uint8_t* p, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
}  // namespace
void v2_gen_tmpl_check(GameState& g, uint16_t chunk, const uint8_t* p, uint32_t n) {
    static const struct { uint16_t cid; uint32_t len, fnv; } CANON[6] = {
        {0x1C1, 48972, 0xB52912B6u}, {0x1C2, 38998, 0x6970ED54u},
        {0x1C3, 42441, 0x43DD1E36u}, {0x1C4, 45316, 0xD8FC7138u},
        {0x1C5, 43864, 0x60B3E0F2u}, {0x1C6, 40787, 0x1C76B9B2u},
    };
    g.eng.gen_tmpl_dirty = false;
    for (int i = 0; i < 6; i++) {
        if (CANON[i].cid != chunk) continue;
        uint32_t h = v2_tmpl_fnv1a(p, n);
        g.eng.gen_tmpl_dirty = (CANON[i].len != n) || (CANON[i].fnv != h);
        if (g.eng.gen_tmpl_dirty)
            v2_log(Log::Content, "V2-GEN: template 0x%X differs from canon "
                    "(len=%u fnv=%08X) — interpreter takes this world\n",
                    chunk, n, h);
        return;
    }
    // Not one of the six canon templates: the gen dispatch never claims the
    // chunk id, so the interpreter is the only executor there. Two cases
    // share this path — the fn-test synthetic worlds (v2_fntest_loop_allowed
    // opens the loop for them anyway) and, UX stage 1, the scene slots'
    // template copies from the LVX trailer (integrate_snes.
    // build_scene_templates: a world template + the D8/D9 scene blocks
    // under a fresh id) — modded content by definition, exactly the
    // "dirty template" case, so the loop gate opens for it.
    g.eng.gen_tmpl_dirty = true;
    if (!v2_fntest_loop_allowed)
        v2_log(Log::Content, "V2-GEN: template 0x%X is not a canon world template "
                "(len=%u) — interpreter takes this world\n", chunk, n);
}

// ---------------------------------------------------------------------------
// Progression: LVX exe_static trailer — extra level slots beyond
// the 48-entry header/template tables (SNES DE exclusives at slots 48-52,
// SMD interlude scenes at 53-57).
// Format (appended to exe_static.bin):
//   "LVX1" u16 n, n × 10B records {level u16, hdr_cid u16, tmpl_cid u16, pw[4]}
//   "LVX2" u16 n, n × 12B records {... + demo_cid u16} — demo_cid != 0 arms
//   the canonical transition machinery on that slot: the chunk is an RLE
//   (keys u16, count u16) input stream played by sub_12d72 (ac=0x8000), the
//   same mechanism the attract demo (1BB) and the ending (1BC) ride on.
//   "LVX3" u16 n, n × 14B records {... + flags u16} — UX plan stage 0:
//   bit0 LVX_FULLSCREEN: the slot is presented on all 200 screen rows (the
//   VGA split-screen HUD band 176..199 shows map rows instead of the HUD —
//   the PC original has no such mode, its line compare is programmed once);
//   bit1 LVX_CAMLOCK: scroll limits forced to (0,0) so the camera stays
//   pinned on the scene field (a 13-row map would otherwise leave 32px of
//   vertical travel for the viking-follow camera).
// No trailer (canonical image) -> count 0 -> every branch below is dead and
// behavior is bit-identical to the original.
// ---------------------------------------------------------------------------
// (LVX_FULLSCREEN / LVX_CAMLOCK: v2_lvx.h.)
//   "LVX4" u16 n, n × 32B records {... + trio 18B} — UX plan stage 1: the
//   scene's three vikings placed INDIVIDUALLY. The 18 bytes are the mode-2
//   position table of sub_11446 → sub_11569 (3 × {x u16, y u16, anim u16},
//   entries in code_seg order 1/0/2 = Erik/Baleog/Olaf — class 1 is Erik,
//   the first spawn lands in object slot 0, the HUD's first portrait; the
//   scene strips proved the colours live; anim is OR'd with
//   the head's spawn anim). The DOS build ships that table (ds:0x8508)
//   zeroed and no code path writes it — a dormant scripted-scene mechanism
//   (the SNES intro placed its trio this way). A slot with bit2 LVX_TRIO
//   gets the table filled from its record right after the level header
//   lands in DS (the header's +0x07 mode byte = 2 selects the path); the
//   canonical head modes (0x10 / 6 / 0) never read the table.
//   "LVX5" u16 n, n × 36B records {... + pin_x u16, pin_y u16} — 2026-09-06:
//   the CAMLOCK camera pin in fields of its own (the LVX3/LVX4 images kept it
//   in flags bits 4-11 / 12-15, colliding with LVX_ALT..LVX_TALL224 — see the
//   struct's comment; those images decode with the pin split out of the flags).
// struct V2LvxEntry: app/lvx.h
V2LvxEntry v2_lvx[32];
int v2_lvx_count = 0;

// the canonical lookup skips the LVX_ALT records: they describe a variant of
// a canonical slot, not a slot of their own (passwords, demo streams, scene
// flags and the F5/F6 range all keep reading the canonical world)
const V2LvxEntry* v2_lvx_find(uint16_t level) {
    for (int i = 0; i < v2_lvx_count; i++)
        if (v2_lvx[i].level == level && !(v2_lvx[i].flags & (LVX_ALT | LVX_CONSOLE))) return &v2_lvx[i];
    return nullptr;
}
// UX stage 7/9: a variant head of a canonical slot (or null) — LVX_ALT = the
// SNES-balance level, LVX_CONSOLE = the console finale; `kind` picks which
const V2LvxEntry* v2_lvx_find_alt(uint16_t level, uint16_t kind) {
    for (int i = 0; i < v2_lvx_count; i++)
        if (v2_lvx[i].level == level && (v2_lvx[i].flags & kind)) return &v2_lvx[i];
    return nullptr;
}

// Demo stream chunk of an LVX slot (0 = none / not an LVX slot).
uint16_t v2_lvx_demo_cid(uint16_t level) {
    const V2LvxEntry* lx = v2_lvx_find(level);
    return lx ? lx->demo_cid : 0;
}

// UX stage 0: LVX flags of a slot (0 = canonical slot / no trailer).
uint16_t v2_lvx_flags(uint16_t level) {
    const V2LvxEntry* lx = v2_lvx_find(level);
    return lx ? lx->flags : 0;
}

// UX stage 0: is the slot currently in the game state (ds:0x25AD, the
// running level id) an LVX full-screen scene? Read from the game's state, the
// same source every v2 mirror renders from; 0 on canonical slots and before
// a level is loaded (the word is zero), so canonical behavior never changes.
int v2_scene_fullscreen(void) {
    const GameState& g = v2_tls_state ? *v2_tls_state : g_game;   // UX stage 9: the presenter's snapshot on its thread
    return (v2_lvx_flags(g.level()) & LVX_FULLSCREEN) ? 1 : 0;
}
// UX stage 9: rows of map the presenter shows for the running level — 176
// (the orig VGA split: HUD band below), 200 on an LVX full-screen scene,
// 224 on an LVX_TALL224 level (the console finale; no HUD band either).
int v2_view_rows(void) {
    if (v2_tls_view_rows) return v2_tls_view_rows;   // a presenter's pass: the rows of the flip it composes, not the level the game has reached
    const GameState& g = v2_tls_state ? *v2_tls_state : g_game;   // the state this thread's passes render (as v2_scene_fullscreen)
    if (g.eng.view_h == 224) return 224;
    return v2_scene_fullscreen() ? 200 : 176;
}

// Parse the trailer from a loaded exe_static image (V2_ONLY main calls it).
void v2_lvx_load(const uint8_t* img, uint32_t size) {
    v2_lvx_count = 0;
    if (size < 6) return;
    // the trailer sits at the very end: scan the last 4+2+36*32 bytes
    uint32_t from = size > 4 + 2 + 36 * 32 ? size - (4 + 2 + 36 * 32) : 0;
    int32_t at = -1;
    int rec = 10;
    for (uint32_t i = from; i + 6 <= size; i++)
        if (!memcmp(img + i, "LVX1", 4) || !memcmp(img + i, "LVX2", 4) ||
            !memcmp(img + i, "LVX3", 4) || !memcmp(img + i, "LVX4", 4) ||
            !memcmp(img + i, "LVX5", 4)) {
            at = (int32_t)i;
            rec = (img[i + 3] == '5') ? 36 : (img[i + 3] == '4') ? 32 : (img[i + 3] == '3') ? 14
                : (img[i + 3] == '2') ? 12 : 10;
        }
    if (at < 0) return;
    uint16_t n = (uint16_t)(img[at + 4] | (img[at + 5] << 8));
    if (n > 32 || (uint32_t)at + 6 + (uint32_t)n * rec > size) return;
    const uint8_t* p = img + at + 6;
    for (uint16_t i = 0; i < n; i++, p += rec) {
        v2_lvx[i].level    = (uint16_t)(p[0] | (p[1] << 8));
        v2_lvx[i].hdr_cid  = (uint16_t)(p[2] | (p[3] << 8));
        v2_lvx[i].tmpl_cid = (uint16_t)(p[4] | (p[5] << 8));
        memcpy(v2_lvx[i].pw, p + 6, 4);
        v2_lvx[i].demo_cid = (rec >= 12) ? (uint16_t)(p[10] | (p[11] << 8)) : 0;
        v2_lvx[i].flags    = (rec >= 14) ? (uint16_t)(p[12] | (p[13] << 8)) : 0;
        memset(v2_lvx[i].trio, 0, sizeof v2_lvx[i].trio);
        if (rec >= 32) memcpy(v2_lvx[i].trio, p + 14, 18);
        if (rec >= 36) {
            v2_lvx[i].pin_x = (uint16_t)(p[32] | (p[33] << 8));
            v2_lvx[i].pin_y = (uint16_t)(p[34] | (p[35] << 8));
        } else if (v2_lvx[i].flags & LVX_CAMLOCK) {
            // legacy LVX3/LVX4 image: the pin lived in flags bits 4-11 / 12-15
            // (the struct's comment) — split it out, the low nibble is the flags
            v2_lvx[i].pin_x = (uint16_t)((v2_lvx[i].flags >> 4) & 0xFF);
            v2_lvx[i].pin_y = (uint16_t)((v2_lvx[i].flags >> 12) & 0xF);
            v2_lvx[i].flags &= 0x000F;
        } else {
            v2_lvx[i].pin_x = v2_lvx[i].pin_y = 0;
        }
    }
    v2_lvx_count = n;
    v2_log(Log::Content, "V2-LVX: %d extra level slots (rec %d):", n, rec);
    for (int i = 0; i < n; i++)
        v2_log(Log::Content, " %d='%c%c%c%c'(hdr %04X fl %02X pin %u,%u)", v2_lvx[i].level,
                v2_lvx[i].pw[0], v2_lvx[i].pw[1], v2_lvx[i].pw[2],
                v2_lvx[i].pw[3], v2_lvx[i].hdr_cid, v2_lvx[i].flags,
                v2_lvx[i].pin_x, v2_lvx[i].pin_y);
    v2_log(Log::Content, "\n");
}
