// locale.cpp — the language banks: the strings and glyph pages of the selected language, the CJK text items.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include "app/locale.h"
#include "app/log.h"
#include "app/parallax.h"
#include "engine/text.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "engine/words.h"
#include "v2_orig.h"
#include "v2_ui.h"

// ============================================================================
// UX stage 6 — language banks (tools/assets/build_locale.py). One mod chunk per
// language at 0x300+: header "LVLB" + code, 390 record offsets, a glyph page in
// the chunk-2 glyph format (codes 0x60+), then the records [w][h][text 0].
// The engine maps the active bank at seg001 VIRTUAL pointers 0x8000+: the
// text-index lookup (sub_12515), the record readers (sub_12529, loc_124c5,
// the op 41/44 dims) and the glyph fetch (sub_1E16D / v2_draw_ui) go through
// v2_text_ptr_of / v2_text_byte / v2_glyph_bytes, which fall through to the
// canonical seg001 / ds:0x687D data unless a bank is active. The English
// original never activates one — its path is byte-identical to before.
// ============================================================================
struct V2Locale { char code[8]; uint16_t cid; };
namespace {
V2Locale v2_locales[16];
int v2_locale_n = 0;                  // slot 0 = the original English (no bank)
uint8_t v2_lang_bank[0x10000];       // records < 0x8000 (virtual pointers), the wide-glyph table beyond
// the bank's XTRA table: (text index >= the 390 of the EXE table, record offset)
// pairs for the strings the content build appends past the table — the scene
// lines of the Genesis interludes at 0x3BA0+ (build_locale.xtra_trailer)
const uint16_t* v2_lang_xtra = nullptr;
uint16_t v2_lang_xtra_n = 0;
}  // namespace
bool v2_lang_on = false;
namespace {
uint16_t v2_lang_nstr = 0, v2_lang_nglyph = 0, v2_lang_g0 = 0x60, v2_lang_nascii = 0;
const uint16_t* v2_lang_offs = nullptr;
const uint8_t* v2_lang_page = nullptr;
int v2_lang_current = 0;
}  // namespace
const uint8_t* v2_lang_wide = nullptr;   // WGLY table: u16 count, entries [u16 cp][u8 w][u8 0][16 x u16 rows]
namespace {
uint16_t v2_lang_wide_n = 0;
}  // namespace
enum { V2_LANG_CID0 = 0x300 };
V2TextItem v2_text_items[V2_TEXT_ITEMS];
void v2_text_items_clear() { memset(v2_text_items, 0, sizeof v2_text_items); }
const uint8_t* v2_lang_wide_glyph(uint32_t cp, uint8_t* w) {
    if (!v2_lang_wide || cp > 0xFFFF) return nullptr;
    int lo = 0, hi = (int)v2_lang_wide_n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        const uint8_t* e = v2_lang_wide + mid * 36;
        uint32_t k = (uint32_t)(e[0] | (e[1] << 8));
        if (k == cp) { *w = e[2]; return e + 4; }
        if (k < cp) lo = mid + 1; else hi = mid - 1;
    }
    return nullptr;
}

void v2_locale_scan() {
    v2_locale_n = 1;
    memcpy(v2_locales[0].code, "en", 3); v2_locales[0].cid = 0;
    static uint8_t tmp[0x10000];
    for (uint16_t cid = V2_LANG_CID0; cid < V2_LANG_CID0 + 15 && v2_locale_n < 16; cid++) {
        uint32_t len = 0;
        if (!v2_parallax_read_private(cid, tmp, sizeof tmp, &len)) break;   // banks are consecutive
        if (len < 0x14 || memcmp(tmp, "LVLB", 4) != 0) break;
        memcpy(v2_locales[v2_locale_n].code, tmp + 4, 8); v2_locales[v2_locale_n].code[7] = 0;
        v2_locales[v2_locale_n].cid = cid;
        v2_locale_n++;
    }
    v2_log(Log::Content, "V2-LOCALE: %d language bank(s):", v2_locale_n - 1);
    for (int i = 1; i < v2_locale_n; i++) v2_log(Log::Content, " %s(%04X)", v2_locales[i].code, v2_locales[i].cid);
    v2_log(Log::Content, "\n");
}
int v2_locale_count() { return v2_locale_n; }
const char* v2_locale_code_at(int i) { return (i >= 0 && i < v2_locale_n) ? v2_locales[i].code : "en"; }
int v2_locale_index_of(const char* code) {
    for (int i = 0; i < v2_locale_n; i++) if (!strcmp(v2_locales[i].code, code)) return i;
    return 0;
}
bool v2_locale_activate(int idx) {
    v2_lang_on = false; v2_lang_current = 0; v2_text_items_clear();
    if (idx <= 0 || idx >= v2_locale_n) return true;
    uint32_t len = 0;
    if (!v2_parallax_read_private(v2_locales[idx].cid, v2_lang_bank, sizeof v2_lang_bank, &len) || len < 0x14) {
        v2_log(Log::Content, "V2-LOCALE: bank %04X (%s) failed to load\n", v2_locales[idx].cid, v2_locales[idx].code);
        return false;
    }
    v2_lang_nstr = (uint16_t)(v2_lang_bank[0x0C] | (v2_lang_bank[0x0D] << 8));
    v2_lang_nglyph = (uint16_t)(v2_lang_bank[0x0E] | (v2_lang_bank[0x0F] << 8));
    v2_lang_g0 = (uint16_t)(v2_lang_bank[0x10] | (v2_lang_bank[0x11] << 8));
    v2_lang_nascii = (uint16_t)(v2_lang_bank[0x12] | (v2_lang_bank[0x13] << 8));   // 0x21.. page after the main page
    v2_lang_offs = (const uint16_t*)(v2_lang_bank + 0x14);
    v2_lang_page = v2_lang_bank + 0x14 + 2 * v2_lang_nstr;
    v2_lang_wide = nullptr; v2_lang_wide_n = 0;
    v2_lang_xtra = nullptr; v2_lang_xtra_n = 0;
    // the trailers, last first: [u32 offset]"XTRA" (the records past the EXE table), then
    // [u32 offset]"WGLY" (the wide-glyph table of a CJK bank) in front of it
    uint32_t end = len;
    if (end >= 8 && memcmp(v2_lang_bank + end - 4, "XTRA", 4) == 0) {
        uint32_t off = (uint32_t)(v2_lang_bank[end - 8] | (v2_lang_bank[end - 7] << 8) | (v2_lang_bank[end - 6] << 16) | (v2_lang_bank[end - 5] << 24));
        if (off + 2 <= end) { v2_lang_xtra_n = (uint16_t)(v2_lang_bank[off] | (v2_lang_bank[off + 1] << 8)); v2_lang_xtra = (const uint16_t*)(v2_lang_bank + off + 2); }
        end = off;
    }
    if (end >= 8 && memcmp(v2_lang_bank + end - 4, "WGLY", 4) == 0) {
        uint32_t off = (uint32_t)(v2_lang_bank[end - 8] | (v2_lang_bank[end - 7] << 8) | (v2_lang_bank[end - 6] << 16) | (v2_lang_bank[end - 5] << 24));
        if (off + 2 <= end) { v2_lang_wide_n = (uint16_t)(v2_lang_bank[off] | (v2_lang_bank[off + 1] << 8)); v2_lang_wide = v2_lang_bank + off + 2; }
    }
    v2_text_items_clear();
    v2_lang_on = true; v2_lang_current = idx;
    v2_log(Log::Content, "V2-LOCALE: %s active (%u strings, %u glyphs, %u wide, %u B)\n", v2_locales[idx].code, v2_lang_nstr, v2_lang_nglyph, v2_lang_wide_n, len);
    return true;
}
// text index -> record pointer (sub_12515): the bank's record when it has one
// External linkage: the transpiled executors (src/sdl/gen/*.gen.inc, separate
// TUs — engine/vm_gen.h declares them) inline sub_12515 / sub_12529 for op 41/44
// and must read through the same two accessors, or the level dialogues of the
// canonical worlds stay English while the interpreted ones translate.
uint16_t v2_text_ptr_of(const uint8_t* seg001, uint16_t idx) {
    if (v2_lang_on) {
        if (idx < v2_lang_nstr) {
            if (v2_lang_offs[idx]) return (uint16_t)(0x8000 + v2_lang_offs[idx]);
        } else if (v2_lang_xtra) {              // past the EXE table: the scene lines (XTRA pairs)
            for (uint16_t k = 0; k < v2_lang_xtra_n; k++)
                if (v2_lang_xtra[2 * k] == idx) return (uint16_t)(0x8000 + v2_lang_xtra[2 * k + 1]);
        }
    }
    return ld16u(seg001 + (uint16_t)(idx << 1));
}
// one byte of a text record by its (possibly virtual) seg001 pointer
uint8_t v2_text_byte(const uint8_t* seg001, uint16_t ptr) {
    if (v2_lang_on && ptr >= 0x8000) return v2_lang_bank[ptr - 0x8000];
    return seg001[ptr];
}
// glyph cell data: the bank's page for its codes, ds:0x687D + idx*72 otherwise
const uint8_t* v2_glyph_bytes(const uint8_t* s, uint16_t glyph_index) {
    uint16_t code = (uint16_t)(glyph_index + 0x10);
    if (v2_lang_on && code >= v2_lang_g0 && code < (uint16_t)(v2_lang_g0 + v2_lang_nglyph))
        return v2_lang_page + (code - v2_lang_g0) * 72;
    if (v2_lang_on && code >= 0x21 && code < (uint16_t)(0x21 + v2_lang_nascii))   // the language's face for the DOS codes
        return v2_lang_page + (v2_lang_nglyph + (code - 0x21)) * 72;
    return s + (uint16_t)(0x687Du + glyph_index * 72u);
}

// loc_124c5: render text from seg001 to glyph buffer.
// Original: reads bytes from es:bx (seg001), writes glyphs via sub_1241e.
// Input: si = start column, di = start row, bx = offset in seg001 (past width/height).
// Uses: word_28514 (width). Writes: word_2854C, glyph buffer.
// UX6 phase 2: a CJK bank record (0x01 marker) — the UTF-8 text becomes a
// text item painted by v2_draw_ui; the cells it covers get the space glyph
// (the box fill; a raw YES/NO word at fixed cells gets them here too) so the
// item lives exactly as long as those cells do.
void v2_text_item_add(uint8_t* s, uint16_t si, uint16_t di, uint16_t bx) {
    V2TextItem* it = nullptr;
    for (auto& t : v2_text_items) if (t.on && t.col == si && t.row == di) { it = &t; break; }
    if (!it) for (auto& t : v2_text_items) if (!t.on) { it = &t; break; }
    if (!it) it = &v2_text_items[0];
    memset(it, 0, sizeof *it); it->on = 1; it->col = si; it->row = di;
    size_t n = 0;
    while (n + 1 < sizeof it->utf8) {
        uint8_t c = v2_lang_bank[(uint16_t)(bx - 0x8000)];
        if (!c) break;
        it->utf8[n++] = (char)c; bx++;
    }
    // cells: one line of 16-px glyphs = 2 rows; width by the bank's advances
    uint16_t row = di, col = si; uint32_t px = 0;
    auto flush = [&](void) {
        uint16_t cells = (uint16_t)((px + 7) / 8);
        for (uint16_t r = 0; r < 2; r++) { uint16_t c2 = col; for (uint16_t k = 0; k < cells; k++) v2_glyph_put_1241e(s, 0x20, c2, (uint16_t)(row + r)); }
        row += 2; px = 0;
    };
    for (size_t i = 0; i < n; ) {
        uint8_t c = (uint8_t)it->utf8[i];
        if (c == 0x0D) { flush(); i++; continue; }
        uint32_t cp; int len = 1;
        if (c < 0x80) cp = c; else if ((c & 0xE0) == 0xC0) { cp = ((c & 0x1F) << 6) | (it->utf8[i+1] & 0x3F); len = 2; }
        else { cp = ((c & 0x0F) << 12) | ((it->utf8[i+1] & 0x3F) << 6) | (it->utf8[i+2] & 0x3F); len = 3; }
        uint8_t w = 8; const uint8_t* g = v2_lang_wide_glyph(cp, &w); (void)g;
        px += w; i += len;
    }
    flush();
}
// UX6 phase 2 tail (2026-09-05): the first free row under a LIVE wide-glyph
// item that spans glyph row `row` (0 when none does). Live = the item's first
// cell still holds the space the item filled in (the box close / sub_12816
// zero the cells); an item spans two cell rows per 16-px line. Row-based on
// purpose: the world scripts type the password letters at fixed cells 18..21
// of one row under the title, and a two-glyph title (zh: 密码, cells 16..19)
// would otherwise split the letters between the rows.
uint16_t v2_text_item_row_after(const uint8_t* s, uint16_t row) {
    for (const auto& it : v2_text_items) {
        if (!it.on) continue;
        if (s[(uint16_t)(0x956C + it.row * 40 + it.col)] != 0x20) continue;
        uint16_t lines = 1;
        for (size_t i = 0; it.utf8[i]; i++) if ((uint8_t)it.utf8[i] == 0x0D) lines++;
        uint16_t end = (uint16_t)(it.row + 2 * lines);
        if (row >= it.row && row < end) return end;
    }
    return 0;
}
// the cells a live wide-glyph item spans on its first line (its UTF-8 text through the bank's advances)
uint16_t v2_text_item_cells(const V2TextItem& it) {
    uint32_t px = 0, best = 0;
    for (size_t i = 0; it.utf8[i]; ) {
        uint8_t c = (uint8_t)it.utf8[i];
        if (c == 0x0D) { if (px > best) best = px; px = 0; i++; continue; }
        uint32_t cp; int len = 1;
        if (c < 0x80) cp = c; else if ((c & 0xE0) == 0xC0) { cp = ((c & 0x1F) << 6) | (it.utf8[i+1] & 0x3F); len = 2; }
        else { cp = ((c & 0x0F) << 12) | ((it.utf8[i+1] & 0x3F) << 6) | (it.utf8[i+2] & 0x3F); len = 3; }
        uint8_t w = 8; v2_lang_wide_glyph(cp, &w); px += w; i += len;
    }
    if (px > best) best = px;
    return (uint16_t)((best + 7) / 8);
}
