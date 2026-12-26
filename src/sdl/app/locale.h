// locale.h — what locale.cpp gives the other files: the language banks: the strings and glyph pages of the selected
// language, the CJK text items.
#pragma once
#include <cstdint>
#include <memory>
#include "v2_gamestate.h"   // GameState

// One language's bank: its chunk as it decompresses, and where the header and the trailers put its parts. The
// activation that makes a bank is its only writer; nothing writes it once it is the active one — the next
// activation makes another. A flip's snapshot keeps the bank that was active at the flip (compose.cpp), and a
// presenter's pass reads that one (v2_tls_lang): the game thread activates another language meanwhile, and the
// cells and the text items of the flip were written under the flip's.
struct V2LangBank;
using V2LangRef = std::shared_ptr<const V2LangBank>;
V2LangRef v2_lang_ref();                            // the game thread's: the active bank (empty: the original English)
extern thread_local const V2LangRef* v2_tls_lang;   // a presenter's pass: the flip's bank in place of the active one

// Glyph cell data: the language bank's page for its codes, ds:0x687D + idx * 72 otherwise.
// (The bank: the active one, or the flip's in a presenter's pass — v2_tls_lang; v2_lang_wide_glyph the same.)
const uint8_t* v2_glyph_bytes(const GameState& g, uint16_t glyph_index);

// UX stage 6 phase 2: a text item of a CJK language bank — a box's UTF-8 text
// (or a raw YES/NO word) that v2_draw_ui paints with the bank's Unifont 16x16
// glyphs over the cells loc_124c5 filled with spaces. Lives while its first
// cell still holds that space (the box close / sub_12816 zero the cells).
// The list is the game thread's alone — its state beside the DS: the text
// commands add and retire the items, v2_text_item_row_after places the
// password letters by them. A flip's snapshot carries a copy (compose.cpp),
// and that copy is what the presenter paints (v2_render_funcs.h
// v2_tls_text_items).
struct V2TextItem { uint8_t on, raw; uint16_t col, row; char utf8[400]; };
enum { V2_TEXT_ITEMS = 8 };
extern V2TextItem v2_text_items[V2_TEXT_ITEMS];
const uint8_t* v2_lang_wide_glyph(uint32_t cp, uint8_t* w);   // 16 rows u16 LE, bit 15 = left; null = none

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
extern bool v2_lang_on;                  // a bank is active (the game thread's)
extern const uint8_t * v2_lang_wide;     // the active bank's wide-glyph table, null when it has none (the game thread's)
void v2_text_items_clear();
void v2_locale_scan();
int v2_locale_index_of(const char* code);
bool v2_locale_activate(int idx);
void v2_text_item_add(GameState& g, uint16_t si, uint16_t di, uint16_t bx);
uint16_t v2_text_item_row_after(const GameState& g, uint16_t row);
uint16_t v2_text_item_cells(const V2TextItem& it);

// The same for a caller that still holds the DS as a pointer; they go when those callers take a GameState.
inline const uint8_t* v2_glyph_bytes(const uint8_t* s, uint16_t glyph_index) { const GameState g{const_cast<uint8_t*>(s)}; return v2_glyph_bytes(g, glyph_index); }
