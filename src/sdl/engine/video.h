// video.h — what video.cpp gives the other files: the VGA side: the pages and their tiles, the scroll bands, the
// sprite engine of seg003, the glyph layer, the page flip.
#pragma once
#include <cstdint>

void v2_vga_mode_restore_1686f(uint8_t* s);   // sub_1686f (seg000): VGA mode restore on exit.
void v2_vga_tile_1689E(uint8_t* s, uint16_t tile_word, uint16_t di_vga);
void v2_dirty_tile_scan_1C8F1(uint8_t* s, uint16_t ax_mask);
void v2_glyph_flush_1E0C7(uint8_t* s);   // sub_1E0C7 (seg003): UI glyph rendering.
void v2_bg_latch_1DE05(uint8_t* s);
void v2_late_sprites_1DD9C(uint8_t* s);
void v2_vga_band_16ded(uint8_t* s);
void v2_vga_scroll_col_left_16e75(uint8_t* s);
void v2_vga_scroll_col_right_16f5f(uint8_t* s);
void v2_vga_scroll_row_top_17049(uint8_t* s);
void v2_vga_scroll_row_bottom_170b9(uint8_t* s);
void v2_clear_pages_16880(uint8_t* s);   // sub_16880: clear VGA pages.
void v2_vga_modex_init_167ff(uint8_t* s);   // sub_167ff / sub_16807: VGA Mode X initialization.
void v2_page_rotate_165aa(uint8_t* shadow);   // sub_165aa standalone — VGA page rotation state machine.
void v2_mark_dirty_left_166e8(uint8_t* s);
// sub_16710 (eips 0x6710..0x673b): same, X right of viewport+0x121 (JLE skip).
void v2_mark_dirty_right_16710(uint8_t* s);
void v2_mark_dirty_top_16694(uint8_t* s);
void v2_mark_dirty_bottom_166bc(uint8_t* s);
void v2_do_render();
extern int v2_pageflip_count;
void v2_page_flip_16775(uint8_t* s);
