// text.cpp — text boxes and the dialogue command queue.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "engine/text.h"
#include "app/locale.h"
#include "debug/probes.h"
#include "engine/fntest.h"
#include "engine/input.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/video.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "render.h"
#include "v2_callcount.h"   // M1 call-parity (#65)
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_obj_view.h"
#include "v2_orig.h"
#include "v2_render_funcs.h"

void v2_fntest_call_1086f(uint8_t* shadow, int max_iters) {
    // battle handler processes ONE cmd (or the empty-tail) per signal —
    // loop it the way the orig loop spins. Empty tail resets both cursors
    // to 0, so "processed the tail" == read==write afterwards.
    for (int i = 0; i < max_iters; i++) {
        bool was_empty = v2gs(shadow).cmd_read() == v2gs(shadow).cmd_write();
        v2_cmd_loop_1086f(shadow);
        if (was_empty) break;
    }
}

// sub_1241e: write single glyph to glyph buffer.
// Original: PUSH si; PUSH di; SHL di,1; ADD si,[di-6CBA]; MOV [si-6A94],al; POP di; POP si; INC si; RETN
// Input: al = character, si = column, di = row.
// Writes: ds:[(uint16_t)(si + ds:[di*2 + 0x9346] + 0x956C)] = al, then si++
void v2_glyph_put_1241e(uint8_t* s, uint8_t ch, uint16_t& si_col, uint16_t di_row) {
    uint16_t di2 = di_row << 1;                                      // SHL di, 1
    uint16_t row_off = *(uint16_t*)(s + (uint16_t)(di2 - LUT_FIELD_OFF));   // [di-6CBAh]
    uint16_t addr = (uint16_t)(si_col + row_off - 0x6A94);           // ADD si,[...]; [si-6A94h]
    v2_gs_evac_mirror_b(s, addr, ch);
    s[addr] = ch;                                                     // MOV [si-6A94h], al
    if (addr >= 0x8200 && addr <= 0x82FF) {
        // v2_dbg_pre_vm_iter: engine/loop.h
        fprintf(stderr, "V2-1241E-WRITE[f%d]: addr=%04X val=%02X si_col=%04X di_row=%04X row_off=%04X\n",
                v2_dbg_pre_vm_iter, addr, (uint8_t)ch, si_col, di_row, row_off);
    }
    si_col++;                                                         // INC si (after POP restores original)
}

// sub_12515: lookup text string pointer from seg001 index table.
// Original: SHL ax,1; MOV si,ax; es=seg001; word_2850A = es:[si]; RETN
// Input: ax = text index. Writes: ds:0x2A (word_2850A).
void v2_text_lookup_12515(uint8_t* s, uint16_t ax) {
    if (!v2_m2c_base) return;
    uint16_t si = ax << 1;                                           // SHL ax, 1
    uint8_t* seg001 = v2_m2c_base + 0x9480;
    uint16_t text_off = v2_text_ptr_of(seg001, ax);                  // es:[si+0] (UX6: the language bank first)
    v2gs(s).text_idx(text_off);                               // MOV word_2850A, ax
    { 
      fprintf(stderr, "V2-2850A-HELPER[f%d]: ax_in=%04X seg001_off=%04X text_off=%04X\n",
              v2_dbg_pre_vm_iter, ax, si, text_off); }
}

// sub_12529: read text dimensions from seg001.
// Original: es=seg001; ah=0; word_28514=es:[bx]; word_28516=es:[bx+1]; bx+=2; RETN
// Input: bx = offset in seg001. Writes: ds:0x34, ds:0x36. Returns: bx advanced by 2.
void v2_text_dims_12529(uint8_t* s, uint16_t& bx) {
    if (!v2_m2c_base) return;
    uint8_t* seg001 = v2_m2c_base + 0x9480;
    uint16_t width = (uint16_t)v2_text_byte(seg001, bx);             // ah=0; al=es:[bx]
    v2gs(s).scratch_34(width);                                  // word_28514
    uint16_t height = (uint16_t)v2_text_byte(seg001, (uint16_t)(bx + 1)); // al=es:[bx+1]
    v2gs(s).scratch_36(height);                                 // word_28516
    bx += 2;                                                         // ADD bx, 2
}

// sub_12549: set text alignment offsets based on parameter.
// Input: ax = alignment type. Reads: ds:0x34 (width), ds:0x36 (height).
// Writes: ds:0x38 (word_28518), ds:0x3A (word_2851A).
void v2_text_align_12549(uint8_t* s, uint16_t ax) {
    uint16_t width = v2gs(s).scratch_34();                         // word_28514
    uint16_t height = v2gs(s).scratch_36();                       // word_28516
    uint16_t x_off, y_off;
    if (ax == 5) {
        // loc_1256f → loc_1257a: x = width-2, y = 0
        x_off = width - 2; y_off = 0;
    } else if (ax == 4) {
        // loc_12577 → loc_1257a: x = 1, y = 0
        x_off = 1; y_off = 0;
    } else if (ax == 1) {
        // loc_1258c → loc_12597: x = 1, y = height-1
        x_off = 1; y_off = height - 1;
    } else if (ax == 2) {
        // loc_12591 → loc_12597: x = width-2, y = height-1
        x_off = width - 2; y_off = height - 1;
    } else if (ax == 0 || ax == 6) {
        // loc_12585 → loc_12597: x = width/2, y = height-1
        x_off = width >> 1; y_off = height - 1;
    } else {
        // default → loc_1257a: x = width/2, y = 0
        x_off = width >> 1; y_off = 0;
    }
    v2gs(s).scratch_38(x_off);                                  // word_28518
    v2gs(s).scratch_3a(y_off);                                  // word_2851A
}

// sub_12388: draw text box frame to glyph buffer.
// Exact replica of original: border chars 0x12-0x19, interior 0x20, scroll indicator 0x1A/0x1B.
// Input: si = column, di = row, ax (on stack) = alignment param (passed as 'align').
// Uses: word_28514 (width), word_28516 (height), word_28518, word_2851A.
// Writes: word_2854C, word_2854E, glyph buffer entries.
void v2_text_frame_12388(uint8_t* s, uint16_t si, uint16_t di, uint8_t align) {
    v2gs(s).text_col(si);                                     // word_2854C = si
    v2gs(s).text_row(di);                                     // word_2854E = di
    uint16_t width = v2gs(s).scratch_34();                         // word_28514
    uint16_t height = v2gs(s).scratch_36();                       // word_28516

    // Top row: left corner + middle + right corner
    v2_glyph_put_1241e(s, 0x12, si, di);                                   // top-left
    { uint16_t cx = width - 2;
      for (uint16_t i = 0; i < cx; i++)
          v2_glyph_put_1241e(s, 0x13, si, di); }                          // top-middle × (width-2)
    v2_glyph_put_1241e(s, 0x14, si, di);                                   // top-right

    // Reset column, next row
    si = v2gs(s).text_col();                                     // si = word_2854C
    di++;                                                             // INC di

    // Middle rows: left border + spaces + right border
    { uint16_t cx = height - 2;
      for (uint16_t r = 0; r < cx; r++) {
          v2_glyph_put_1241e(s, 0x15, si, di);                             // left border
          { uint16_t dx = width - 2;
            for (uint16_t c = 0; c < dx; c++)
                v2_glyph_put_1241e(s, 0x20, si, di); }                    // interior spaces
          v2_glyph_put_1241e(s, 0x16, si, di);                             // right border (ax=0x16)
          si = v2gs(s).text_col();                               // reset column
          di++;                                                       // next row
      }
    }

    // Bottom row: left corner + middle + right corner
    v2_glyph_put_1241e(s, 0x17, si, di);                                   // bottom-left
    { uint16_t cx = width - 2;
      for (uint16_t i = 0; i < cx; i++)
          v2_glyph_put_1241e(s, 0x18, si, di); }                          // bottom-middle
    v2_glyph_put_1241e(s, 0x19, si, di);                                   // bottom-right

    // Scroll indicator (0x1A/0x1B glyphs), orig 4698-4714.
    // History: cherry-pick 3f2114a once skipped this block in BOTH mirrors
    // (stale 0x1A/0x1B triangle after dialog dismissal — loc_12758 cleanup
    // not called for this bubble type). The orig-side goto is currently
    // DISABLED (see the note at eip 0x23F1: isolating a ds:0x7EFE divergence),
    // so both mirrors render the indicator — they must stay in lockstep.
    if (align != 6) {                                                 // 4698-4699 CMP al, 6; JZ loc_12415
        uint16_t ind_di = v2gs(s).text_row() + v2gs(s).scratch_3a(); // word_2854E + word_2851A
        uint16_t ind_si = v2gs(s).text_col() + v2gs(s).scratch_38(); // word_2854C + word_28518
        uint8_t ind_ch;
        if (v2gs(s).scratch_3a() != 0) {                          // CMP word_2851A, 0
            ind_ch = 0x1A;                                           // scroll indicator right
        } else {
            ind_ch = 0x1B;                                           // scroll indicator left
        }
        v2_glyph_put_1241e(s, ind_ch, ind_si, ind_di);                    // call sub_1241e
    }
    (void)align;

    // Restore original si, di
    si = v2gs(s).text_col();                                     // si = word_2854C
    di = v2gs(s).text_row();                                     // di = word_2854E
    // (si, di returned via caller's variables; original returns in registers)
}

void v2_text_render_124c5(uint8_t* s, uint16_t si, uint16_t di, uint16_t bx) {
    if (!v2_m2c_base) return;
    uint8_t* seg001 = v2_m2c_base + 0x9480;
    v2gs(s).text_col(si);                                     // MOV word_2854C, si
    if (v2_lang_on && v2_lang_wide && bx >= 0x8000 && v2_text_byte(seg001, bx) == 0x01) {   // UX6 phase 2
        v2_text_item_add(s, si, di, (uint16_t)(bx + 1));
        return;
    }
    // a plain string drawn from a cell a live wide item holds replaces the item
    // (the title script prints its 16-space blank over the NEW GAME / QUIT rows
    // in the password mode; the cells stay spaces, so the item would stay lit)
    if (v2_lang_on && v2_lang_wide) {
        for (auto& it : v2_text_items) {
            if (!it.on) continue;
            uint16_t lines = 1; for (size_t i = 0; it.utf8[i]; i++) if ((uint8_t)it.utf8[i] == 0x0D) lines++;
            if (di >= it.row && di < it.row + 2 * lines && si >= it.col && si < it.col + v2_text_item_cells(it)) it.on = 0;
        }
    }
    uint16_t cx = v2gs(s).scratch_34() - 2;                       // MOV cx, word_28514; SUB cx, 2

    while (true) {                                                    // loc_124d8
        uint8_t al = v2_text_byte(seg001, bx);                       // MOV al, es:[bx]
        if (al == 0) break;                                          // CMP al, 0; JZ loc_12509
        if (al == 0x0D) {                                            // CMP al, 0Dh; JNZ loc_12502
            // CR: fill rest of line with spaces
            if (cx != 0) {                                           // JCXZ loc_124ec
                while (cx > 0) {                                     // loc_124e5
                    v2_glyph_put_1241e(s, 0x20, si, di);                   // call sub_1241e(0x20)
                    cx--;                                             // LOOP
                }
            }
            // Next line
            cx = v2gs(s).scratch_34() - 2;                        // MOV cx, word_28514; SUB cx, 2
            di++;                                                     // INC di
            si = v2gs(s).text_col();                             // MOV si, word_2854C
            al = v2_text_byte(seg001, bx);                            // MOV al, es:[bx]
            if (al == 0) break;                                      // CMP al, 0; JZ loc_12509
            bx++;                                                     // INC bx
            continue;                                                 // JMP loc_124d8
        }
        // Normal character
        v2_glyph_put_1241e(s, al, si, di);                                 // loc_12502: call sub_1241e
        bx++;                                                         // INC bx
        cx--;                                                         // DEC cx
    }
}

// loc_124A9: full text rendering with dimensions lookup.
// Original flow: sub_12515 → sub_12529 → sub_12549 → sub_12388 → loc_124c5.
// sub_12549 at eip=0x24B9 (recovered: E8 8D 00, decompiler omitted).
// Input: si = start column, di = start row. Uses ds:0x2A (text index set by caller).
[[maybe_unused]] static void v2_text_box_124A9(uint8_t* s, uint16_t si, uint16_t di) {
    if (!v2_m2c_base) return;
    uint16_t bx = v2gs(s).text_idx();                           // MOV bx, word_2850A
    v2_text_dims_12529(s, bx);                                              // sub_12529 (bx += 2)
    // sub_12549: ax = height from sub_12529 (word_28516)
    uint16_t ax_h = v2gs(s).scratch_36();
    v2_text_align_12549(s, ax_h);                                            // sub_12549 at eip=0x24B9
    uint16_t save_si = si, save_di = di;
    v2_text_frame_12388(s, si, di, (uint8_t)ax_h);                          // sub_12388 (PUSHes ax for CMP al,6)
    di = save_di + 1;
    si = save_si + 1;
    v2_text_render_124c5(s, si, di, bx);
}

// sub_12816: clear UI glyph list — byte_31A4B=0, clear 0x1B8 words at ds:0x956C
void v2_glyph_list_clear_12816(uint8_t* s) {
    // v2_dbg_pre_vm_iter: engine/loop.h
    fprintf(stderr, "V2-DLG-CLR[f%d]: sub_12816 lvl=%04X 956B_before=%02X\n",
        v2_dbg_pre_vm_iter, v2gs(s).level(), v2gs(s).glyph_dirty_b());
    v2gs(s).glyph_dirty_b(0); // byte_31A4B
    memset(s + DS_GLYPH_BUF, 0, 0x1B8 * 2); // REP STOSW
    v2_gs_evac_mirror_span(s, DS_GLYPH_BUF, 0x1B8 * 2);
    v2_text_items_clear();                   // UX6 phase 2: the CJK text items die with the cells
}
void v2_fntest_call_sub_12816(uint8_t* test_shadow) { v2_glyph_list_clear_12816(test_shadow); }
void v2_fntest_call_sub_12549(uint8_t* test_shadow, uint16_t ax) { v2_text_align_12549(test_shadow, ax); }
uint16_t v2_fntest_call_sub_1241e(uint8_t* test_shadow, uint16_t al, uint16_t si, uint16_t di) {
    uint16_t si2 = si;
    v2_glyph_put_1241e(test_shadow, (uint8_t)al, si2, di);
    return si2;
}
void v2_fntest_call_sub_12515(uint8_t* test_shadow, uint16_t ax) { v2_text_lookup_12515(test_shadow, ax); }
uint16_t v2_fntest_call_sub_12529(uint8_t* test_shadow, uint16_t bx) {
    uint16_t bx2 = bx;
    v2_text_dims_12529(test_shadow, bx2);
    return bx2;
}

void v2_fntest_call_12388(uint8_t* shadow, uint16_t si, uint16_t di, uint16_t ax) {
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = shadow;
    v2_text_frame_12388(shadow, si, di, (uint8_t)ax);
    v2_vm_acc_base = saved_acc;
}

// V2_PHASE_PRE_SUB_1086F handler — processes ONE shadow cmd in lockstep with
// orig sub_1086f. orig signals AFTER its own dispatch (see seg000.cpp eip 0x894).
// orig's sub_10138 (called same iter) may block in viking switch wait loop, so
// v2 only progresses one cmd per signal — keeping v2 in visual sync with orig.
// When shadow queue is drained (rd==wr), reset both pointers (mirrors orig
// loc_108a5: word_2A66F=0, word_2B044=0) and do one final swap.
void v2_cmd_loop_1086f(uint8_t* s) {
    uint16_t bx_read = v2gs(s).cmd_read();
    uint16_t bx_write = v2gs(s).cmd_write();
    if (bx_read == bx_write) {
        // Drained — orig at loc_108a5: clear pointers + sub_16775 + sub_10130
        v2gs(s).cmd_write(0);
        v2gs(s).cmd_read(0);
        v2_page_flip_16775(s); v2_swap_render_buf();
        v2_vsync_wait_10130(s);
        return;
    }

    // Per-iter prelude: clear blink on viking sprite (orig eip 0x879..0x887)
    uint16_t si_v = v2gs(s).active_viking();
    uint16_t di_v = *(uint16_t*)(s + si_v + OBJ_SUB_SLOT);
    ObjMem{s, (uint16_t)(di_v)}.w16(OBJ_SPRITE_FLAGS, (uint16_t)(ObjMem{s, (uint16_t)(di_v)}.u16(OBJ_SPRITE_FLAGS) & (0xDFFF)));
    v2_objmem_w8(s, (uint16_t)((di_v) + OBJ_DIRTY_MODE), (uint8_t)(2));

    uint16_t cmd_type = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_BUF));
    // #88: also show the REAL-world queue pointers at this exact moment —
    // detects real-side clobber/consumption while orig waits on the barrier.
    {
        uint16_t rwr = 0xDEAD, rrd = 0xDEAD;
        if (v2_m2c_base && v2_current_ds_val) {
            uint8_t* rds = v2_m2c_base + ((uint32_t)v2_current_ds_val << 4);
            rwr = v2gs(rds).cmd_write();
            rrd = v2gs(rds).cmd_read();
        }
        fprintf(stderr, "V2-1086f[lv=%04X]: rd=%04X wr=%04X cmd=%d | real rd=%04X wr=%04X\n",
                v2gs(s).level(), bx_read, bx_write, cmd_type, rrd, rwr);
    }

    // Dispatch one cmd (handlers verified line-by-line vs orig off_2b086 table)
    if (cmd_type == 0) {
        v2_cmd_text_12709(s, bx_read);          // sub_12709 (extracted)
        bx_read += 0x0A;
    } else if (cmd_type == 0x0A) {
        uint16_t di_pos = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_DI));
        uint16_t si_pos = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_SI));
        uint16_t bx_text = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_PARAM));
        v2gs(s).scratch_34(2);
        v2_text_render_124c5(s, si_pos, di_pos, bx_text);
        v2gs(s).glyph_dirty_b(1);
        bx_read += 0x08;
    } else if (cmd_type == 6) {
        // off_2B086[6] = loc_127e4: palette color 3 update (orig OUT 0x3C8,3 +
        // three OUT 0x3C9). Second copy of the handler (first: v2_run_animation_vm
        // transition path) — #39 root cause: this copy updated ds:0x7F0B/C/D but
        // NOT the shadow DAC, so the intro's color-3 pulse froze in v2's DAC
        // model while orig's setPalette mirror kept pulsing.
        uint16_t cx = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_SI));
        cx <<= 1;
        uint8_t r = (uint8_t)(cx & 0x3E); v2gs(s).pal_src_bset(DS_DAC_R - DS_PAL_SRC, r);
        cx >>= 5;
        uint8_t g = (uint8_t)(cx & 0x3E); v2gs(s).pal_src_bset(DS_DAC_G - DS_PAL_SRC, g);
        cx >>= 5;
        uint8_t b = (uint8_t)(cx & 0x3E); v2gs(s).pal_src_bset(DS_DAC_B - DS_PAL_SRC, b);
        v2_dac_shadow[9] = r; v2_dac_shadow[10] = g; v2_dac_shadow[11] = b; // shadow DAC (task #22)
        bx_read += 4;
    } else if (cmd_type == 8) {
        uint8_t ch = (uint8_t)*(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_SI));
        uint16_t si_pos = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_DI));
        uint16_t di_pos = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_PARAM));
        // UX6 phase 2 tail: a glyph typed at fixed cells (the world scripts'
        // op 50: the password letters at row 12 under the PASSWORD title of
        // the 10x4 box at (15,10)) moves to the first row under a live 16-px
        // item that spans its row — the CJK title takes rows 11-12, the CJK
        // record is 5 rows tall, so the letters sit on row 13 inside the
        // box. No wide item ever exists without a CJK bank: the canonical
        // path is untouched.
        if (v2_lang_on && v2_lang_wide) {
            uint16_t after = v2_text_item_row_after(s, di_pos);
            if (after) di_pos = after;
        }
        v2_glyph_put_1241e(s, ch, si_pos, di_pos);
        v2gs(s).glyph_dirty_b(1);
        bx_read += 0x08;
    } else if (cmd_type == 2) {
        // off_2B086[2] = loc_12758. Line-by-line mirror of orig (seg000:6304-6355).
        // Each block annotated with orig eip (01A2:XXXX).
        v2gs(s).text_fullscreen(1);                          // 01A2:2759 mov word_31A49, 1
        v2gs(s).ui_throttle(0);                          // 01A2:275F mov word_31DBC, 0
        if (v2gs(s).level_flags_b() & 0xE0) {                                // 01A2:2765 test byte_2AAAF, 0E0h
            v2_page_flip_16775(s); v2_swap_render_buf();             // 01A2:276C sub_16775
            v2_vsync_wait_10130(s);                                   // 01A2:276F sub_10130
            v2_draw_ui(v2_current_ds_val);                     // m2c port: v2_draw_ui (was inline before sub_1E0C7)
            v2_glyph_flush_1E0C7(s);                                   // 01A2:2772 sub_1E0C7
        }
        // loc_12777 (gameplay path)
        v2_page_flip_16775(s); v2_swap_render_buf();                 // 01A2:2777 sub_16775
        v2_vsync_wait_10130(s);                                       // 01A2:277A sub_10130
        // m2c port: v2_draw_tiles + v2_draw_sprites + v2_draw_ui BEFORE sub_1DE05
        // (eip 01A2:277D in orig — inline insertion). Without these, v2_render_buf
        // never gets full clear → dialog text pixels accumulate across cmd dispatches.
        v2_draw_tiles(v2_current_ds_val);
        v2_pixwatch_stage("p4-tiles");
        v2_draw_sprites(v2_current_ds_val);
        v2_pixwatch_stage("p4-sprites");
        v2_draw_ui(v2_current_ds_val);
        v2_bg_latch_1DE05(s);                                       // 01A2:277D sub_1DE05
        v2_page_rotate_165aa(s);                                       // 01A2:2782 sub_165aa (bit-exact, no sub_16661)
        v2_late_sprites_1DD9C(s);                                       // 01A2:2785 sub_1DD9C
        v2_draw_flagged_tiles(v2_current_ds_val);              // m2c port: v2_draw_flagged_tiles BEFORE sub_1c8f1
        v2_dirty_tile_scan_1C8F1(v2_vm_shadow_ds, 0xFFFE);                 // 01A2:278D sub_1C8F1(ax=FFFE)
        v2_draw_ui(v2_current_ds_val);                         // m2c port: v2_draw_ui BEFORE sub_1E0C7
        v2_glyph_flush_1E0C7(s);                                       // 01A2:2792 sub_1E0C7
        // ---- second sub-frame ----
        v2_page_flip_16775(s); v2_swap_render_buf();                 // 01A2:2797 sub_16775
        v2_vsync_wait_10130(s);                                       // 01A2:279A sub_10130
        v2_draw_tiles(v2_current_ds_val);                      // m2c port: full redraw #2 before sub_1DE05
        v2_draw_sprites(v2_current_ds_val);
        v2_draw_ui(v2_current_ds_val);
        v2_bg_latch_1DE05(s);                                       // 01A2:279D sub_1DE05
        // №53: orig 01A2:27A2 calls ONLY sub_165aa (no sub_16661/sub_1406d)
        v2_page_rotate_165aa(s);                               // 01A2:27A2 sub_165aa
        v2_late_sprites_1DD9C(s);                                       // 01A2:27A5 sub_1DD9C
        v2_draw_flagged_tiles(v2_current_ds_val);              // m2c port: before sub_1c8f1
        v2_dirty_tile_scan_1C8F1(v2_vm_shadow_ds, 0xFFFE);                 // 01A2:27AD sub_1C8F1(ax=FFFE)
        v2_page_flip_16775(s); v2_swap_render_buf();                 // 01A2:27B2 sub_16775
        v2_vsync_wait_10130(s);                                       // 01A2:27B5 sub_10130
        v2gs(s).text_fullscreen(0);                          // 01A2:27B8 mov word_31A49, 0
        v2gs(s).glyph_dirty_b(0);                                         // 01A2:27BE mov byte_31A4B, 0
        v2gs(s).ui_throttle(0);                          // 01A2:27C3 mov word_31DBC, 0
        memset(s + DS_GLYPH_BUF, 0, 0x1B8 * 2);                      // 01A2:27CC..27D4 rep stosw (ax=0, cx=1B8)
        v2_gs_evac_mirror_span(s, DS_GLYPH_BUF, 0x1B8 * 2);
        bx_read += 2;                                          // 01A2:27D7 add bx, 2
    } else if (cmd_type == 4) {
        v2gs(s).frame_flags(v2gs(s).frame_flags() | (4));
        bx_read += 2;
    } else {
        bx_read += 2;
    }
    // orig eip 0x894: MOV word_2b044, bx — save advanced read pos
    v2gs(s).cmd_read(bx_read);

    // ============================================================================
    // orig eip 0x898: v2_draw_ui + sub_1E0C7 (renders shadow UI to render buffer)
    //
    // DIVERGENCE FROM ORIGINAL: extra v2_draw_tiles + v2_draw_sprites calls.
    //
    // WHY ORIG WORKS WITHOUT FULL REDRAW HERE:
    // Lost Vikings uses VGA Mode-X with 3 independent display pages at fixed
    // memory offsets 0, 0x3400, 0x6800 (256KB VGA memory total). Active page is
    // selected by CRTC Start Address registers 0x0C/0x0D (written by sub_16775).
    // Drawing functions target the "current write page" (offset in ds:0x92F9),
    // sub_165aa cycles the page index between sub-frames.
    //
    // Orig dispatch flow:
    //   cmd_type=2 sub-frame 1: tiles+sprites+UI written to page X, sub_16775
    //                           displays X → user sees clean frame X
    //   cmd_type=2 sub-frame 2: same on page Y, sub_16775 displays Y
    //   (between cmd dispatches): sub_1E0C7 here writes UI to CURRENT write page;
    //   but display is still showing PREVIOUSLY-set page, and the next sub_16775
    //   (in next cmd_type=2 or the viking-switch wait loop) selects a different
    //   page that ALSO has full tiles+sprites from earlier full-redraw passes.
    //   Result: per-page accumulation is bounded; rotation gives "fresh page"
    //   appearance because each page was fully redrawn at its last cmd_type=2.
    //
    // WHY V2 NEEDS THE EXTRA REDRAW:
    // v2_render_buf is a SINGLE buffer (320x200, no Mode-X pages). sub_16775 is
    // a no-op for compositing; v2_swap_render_buf just copies render→display.
    // So a bare v2_draw_ui here writes glyphs on top of WHATEVER was last left
    // in v2_render_buf — typically tiles+sprites+previous dialog text from the
    // last cmd_type=2 render. Box A pixels persist; box B drawn on top; viking-
    // switch wait swaps the dirty render_buf into display_buf → user sees both.
    //
    // The full v2_draw_tiles + v2_draw_sprites pair before v2_draw_ui rebuilds
    // the buffer from scratch, mimicking the "fresh page" effect orig gets for
    // free from page rotation. Cost: full redraw per cmd dispatch instead of
    // only per page-flip in orig, but cmd dispatch rate is bounded and this
    // path runs only when cmd queue is non-empty.
    // ============================================================================
    v2_draw_tiles(v2_current_ds_val);
    v2_draw_sprites(v2_current_ds_val);
    v2_draw_ui(v2_current_ds_val);
    v2_glyph_flush_1E0C7(s);
    // sub_12352 (orig eip 0x089D inside sub_1086f main loop, after dispatch).
    // MUST be full v2_read_input_12352_iter — drains sdl_input_press_edges + LAYER 1/2
    // consume. Previously was a simplified inline (ax=v2_input_or; no drain) →
    // press_edges accumulated until next v2_read_input_12352_iter call (e.g., wait loop's
    // v2_run_viking_switch_loop) which then drained → cleared 0x3BA bit → fired
    // edge → wait #2 instant exit on stale state. Mirror orig: same drain logic
    // every sub_12352 call site, no shortcut version.
#ifdef V2_ONLY
    v2_read_input_12352_iter(s);
#else
    {
        uint16_t ax = 0;
        if (v2gs(s).joystick_present() != 0) ax = v2gs(s).input_joy();
        ax = v2_input_or(s, ax);
        v2gs(s).input_keys(ax);
        uint16_t prev = v2gs(s).input_prev();
        v2gs(s).input_edges((ax ^ prev) & ax);
        v2gs(s).input_prev(ax);
    }
#endif
    // sub_10138 emulation: orig (eip 0x138-0x14A) tests bits 4/1/2 of word_28814:
    //   bit 4 (val=4) → loc_10164: AND ~4, fall through to loc_10169 viking switch wait
    //   bit 0 (val=1) → loc_10151: TRANSITION (sub_1774F + sub_14207 + sub_11080)
    //   bit 1 (val=2) → loc_1014b: word_2AAA9=0x25, fall through to loc_10151
    // Test mode: orig main thread blocks in loc_10169 inner loop (signaling
    // V2_PHASE_VIKING_SWITCH_LOOP per iter to v2). v2 mirror just mirrors AND of
    // bit 2 and waits for next per-iter signal at top of sub_1086f loop.
    // V2_ONLY mode: orig main thread doesn't exist → v2 mirror must loop the
    // viking switch wait LOCALLY (mirror of orig loc_10169 looping until input).
    {
        uint16_t btns = v2gs(s).frame_flags();
        if (btns & 4) {
            v2gs(s).frame_flags(v2gs(s).frame_flags() & (0xFFFB));
#ifdef V2_ONLY
            // V2_SNAP_WAIT=1: dump the frame shown during the FIRST dialog /
            // viking-switch wait to /tmp/ladder_wait.ppm (the password box at
            // a level start sits in this wait; V2_LADDER_SNAP cannot see it —
            // the per-frame counter does not advance here).
            {
                static int _sw = -1;
                if (_sw < 0) { const char* e = getenv("V2_SNAP_WAIT"); _sw = (e && *e) ? 1 : 0; }
                if (_sw == 1) { v2_do_render(); v2_dbg_dump_frame_ppm("/tmp/ladder_wait.ppm"); _sw = 2; }
            }
            // Mirror orig loc_10169 inner loop (eips 0x169..0x18F): loops calling
            // sub_12352+sub_101be+3×(sub_16775+sub_10130+sub_108c8) until input flag
            // (word_28898 & 0xC0C0) detected. Use return value — function resets
            // ds:0x3B8 to 0 on exit via second sub_12352, so external check fails.
            while (!need_quit) {
                if (v2_run_viking_switch_loop(s)) break;  // input received → exit
            }
#endif
        } else if (btns & 1) {
            v2_run_transition_chain(s);
        } else if (btns & 2) {
            v2gs(s).level_load(0x25);
            v2_run_transition_chain(s);
        }
    }
}

// sub_11cbb mirror: full pause/inventory interaction body (one orig iteration).
// Mirrors seg000 lines 3718-3989. Two modes:
//   Mode 0 (word_28927 == 0): item selection / category navigation.
//   Mode 1 (word_28927 == 1): item carry — viking switch + slot placement.
// Returns true if loop should exit (orig STC = exit pause loop).
// sub_12709: dialog-box command — fields from the cmd buffer entry at bx:
// align=[bx+1DAD], di=[bx+1DAB], si=[bx+1DA9], text=[bx+1DAF]; then 12529
// (dims) + 12549 (align) + 12388 (frame at si/di) + loc_124c5 (text at
// si+1/di+1) + [31A4B]=1.
void v2_cmd_text_12709(uint8_t* s, uint16_t bx_read) {
    uint16_t ax_align = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_PARAM));
    uint16_t di_pos = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_DI));
    uint16_t si_pos = *(uint16_t*)(s + (uint16_t)(bx_read + DS_CMD_ENTRY_SI));
    uint16_t bx_text = *(uint16_t*)(s + (uint16_t)(bx_read + 0x1DAF));
    v2_text_dims_12529(s, bx_text);
    v2_text_align_12549(s, ax_align);
    uint16_t save_si = si_pos, save_di = di_pos;
    v2_text_frame_12388(s, si_pos, di_pos, (uint8_t)ax_align);
    v2_text_render_124c5(s, save_si + 1, save_di + 1, bx_text);
    v2gs(s).glyph_dirty_b(1);
}

// sub_1265b: print text ax at (si, di) — sub_12515(ax) + bx=[2850A] +
// JMP loc_124c5 with the RAW si/di (the +1 offsets belong to the 124a9/
// 12709 frame-then-text callers, NOT to this helper — №45).
void v2_text_print_1265b(uint8_t* s, uint16_t ax, uint16_t si, uint16_t di) {
    v2_cc_v2_hit(CC_1265B);   // M1 wave-2 (#65)
    v2_text_lookup_12515(s, ax);
    uint16_t bx = v2gs(s).text_idx();
    v2_text_render_124c5(s, si, di, bx);
}
