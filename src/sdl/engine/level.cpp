// level.cpp — loading a level: the head, the templates, the sprite and animation banks, the first render.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <atomic>
#ifndef _WIN32
#include <unistd.h>    // _exit, close, syscall — some libcs pull these in transitively, Ubuntu's does not.
#endif
#include "engine/level.h"
#include "app/lvx.h"
#include "app/parallax.h"
#include "engine/camera.h"
#include "engine/fntest.h"
#include "engine/hud.h"
#include "engine/input.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/objects.h"
#include "engine/palette.h"
#include "engine/resources.h"
#include "engine/sound.h"
#include "engine/text.h"
#include "engine/video.h"
#include "engine/vm_collision.h"
#include "engine/vm_core.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "render.h"
#include "presenter.h"
#include "v2_callcount.h"   // M1 call-parity (#65)
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_lvx.h"
#include "v2_obj_view.h"
#include "v2_render_funcs.h"
#include "v2_snes_sound.h"   // UX stage 10: the SNES DE sound option (hooks below)
#include "v2_ui.h"
#include "verify/ds_verify.h"
#include "verify/judge.h"
#include "verify/psnap.h"

// UX stage 9: the console-finale variant head is loaded (v2_load_template);
// op 13/D9 then keeps palette row 192 for the crowd like the SNES does
bool v2_console_variant = false;

// Snapshot of orig DS taken right after orig sub_115d2 completes.
// Used by v2 to compare sub_115d2 output (exact same point in execution).
uint8_t v2_115d2_snapshot[0x10000];
bool v2_115d2_snapshot_valid = false;

// v2_load_chunk_10cd8: exact copy of orig sub_10cd8 (read_and_display_raw_chunk).
// Orig flow:
//   1. plane_size = read 2 bytes from DATA.DAT into ds:0x2BBC
//   2. chunk_addr = ds:0x2E77 (chunk segment)
//   3. fread plane_size*4 bytes into raddr(chunk_addr, 0)
//   4. if (display_offset == 0) v2_draw_hud_background(ds, chunk_addr, plane_size)
//      else                     v2_draw_viewport_chunk(chunk_addr, plane_size)
//   5. VGA OUTs + MOVSW (commented in v2)
// Args: ax = chunk_id, di = display_offset (VGA dest)
void v2_load_chunk_10cd8(uint8_t* shadow, uint16_t ax, uint16_t di) {
    uint16_t chunk_seg = v2gs(shadow).seg_chunk();
    if (ax == 0xFFFA) return;   // orig: early RETN before any fread — no DS writes
    // №46: orig freads the 8-byte chunk-table entry into ds:0x2BB4 before the
    // plane_size read — mirror it into shadow (unit-32 compared it via hdr10_out,
    // but this battle glue never wrote it).
    uint16_t plane_size = v2_read_raw_chunk(ax, v2_vm_shadow_chunk, V2_CHUNK_SHADOW_SIZE,
                                            shadow + DS_CHUNK_HDR);
    if (plane_size == 0) return;    // orig error paths → sub_10dba DOS-abort (class E)
    v2gs(shadow).decomp_size(plane_size); // ds:0x2BBC = plane_size (mirror orig)
    { static int tr = -1; if (tr < 0) tr = getenv("V2_FLIP_DUMP") ? 1 : 0;   // debug: every raw picture chunk the game shows
      if (tr) fprintf(stderr, "V2-CHUNKBLIT: chunk %04X di %04X plane_size %u level %d seg %04X\n", ax, di, plane_size, (int)v2gs(shadow).level(), chunk_seg); }
    if (di == 0) {
        v2_draw_hud_background(v2_current_ds_val, chunk_seg, plane_size);
    } else {
        v2_draw_viewport_chunk(chunk_seg, plane_size);
    }
    // shadow-VGA: replay the orig 4-plane VGA copy (read_and_display_raw_chunk,
    // seg000 eips 0xD50..0xD8A: OUT plane select + MOV A000:[di+i] ← chunk[p*ps+i]).
    {
        v2_vga_bg_writer = true;   // the background VGA (v2_render_funcs.h): a picture chunk is background too
        for (uint32_t p = 0; p < 4; p++)
            for (uint32_t i = 0; i < plane_size; i++)
                v2_vga_glyph_px((uint16_t)(di + i), p,
                                v2_vm_shadow_chunk[(uint32_t)plane_size * p + i]);
        v2_vga_bg_writer = false;
    }
}

// ============================================================================
// V2 Level Init — exact replica of sub_11080 + all sub-functions
// ============================================================================

// sub_1450b (seg000): save game state.
// Original: seg000 lines 9467-9482 (eip 0x450B..0x452F).
// DS writes: ds:0x342 = al<<1, ds:0x343 = si<<1 (byte), ds:0x344 = di<<1 (byte),
//            ds:0x7EFD |= 1, ds:0x7EFE = 4, ds:0x7F00 = 0x8202.
// Then JMP sub_10E99 (palette correction).
void v2_save_game_1450b(uint8_t* s, uint8_t al, uint16_t si, uint16_t di) {
    v2_cc_v2_hit(CC_1450B);   // M1 wave-2 (#65)
    v2gs(s).pal_shade_r_b((uint8_t)(al << 1));                                // SHL al, 1; MOV ds:342h, al
    v2gs(s).pal_shade_g_b((uint8_t)((uint8_t)si << 1));                       // SHL al, 1; MOV ds:343h, al
    v2gs(s).pal_shade_b_b((uint8_t)((uint8_t)di << 1));                       // SHL al, 1; MOV ds:344h, al
    v2gs(s).pal_flags_b(v2gs(s).pal_flags_b() | (1));                                                 // OR byte ptr ds:7EFDh, 1
    { static int _lr=-1; if(_lr<0) _lr=getenv("V2_LADDER_TRACE")?1:0;
      if(_lr){ fprintf(stderr, "LADDER[f%d] req4-set @site2\n", v2_dbg_pre_vm_iter);} }
    v2gs(s).pal_req(4);                                   // MOV word ptr ds:7EFEh, 4
    v2gs(s).pal_src_ptr(DS_PAL_OUT);                              // MOV word ptr ds:7F00h, 8202h
    // JMP sub_10E99: palette correction — writes 768 bytes to ds:0x8202
    v2_pal_correct_10e99(s);
}
static void v2_level_init_render_115d2(uint8_t* s);
void v2_fntest_call_115d2(uint8_t* shadow) {
#ifdef V2_RENDER_FROM_SHADOW
    // unit world: the draw layer gates on v2_vm_in_frame (render thread
    // frame bracket) — arm it for the mirrored call (declared in v2_render_funcs.h).
    bool save = v2_vm_in_frame; v2_vm_in_frame = true;
    v2_level_init_render_115d2(shadow);
    v2_vm_in_frame = save;
#else
    v2_level_init_render_115d2(shadow);
#endif
}

// sub_111a1: clear sprite table — 0xE00 words at ds:0x44D
static void v2_clear_sprite_table_111a1(uint8_t* s) {
    memset(s + OBJ_SPRITE_FLAGS, 0, 0xE00 * 2);
    v2_gs_evac_mirror_span(s, OBJ_SPRITE_FLAGS, 0xE00 * 2);
}

// sub_11192: clear bit flags — 16 bytes at ds:0x356
static void v2_clear_bit_flags_11192(uint8_t* s) {
    for (int i = 0; i < 0x10; i++) s[0x356 + i] = 0;
    v2_gs_evac_mirror_span(s, 0x356, 0x10);  // stage-4 bridge
}

// sub_111df: clear viking state bytes
static void v2_clear_viking_state_111df(uint8_t* s) {
    v2gs(s).pal_shade_r_b(0); // byte_28822
    v2gs(s).pal_shade_g_b(0); // byte_28823
    v2gs(s).pal_shade_b_b(0); // byte_28824
    v2gs(s).pal_shade_r2_b(0); // byte_28825
    v2gs(s).pal_shade_g2_b(0); // byte_28826
    v2gs(s).pal_shade_b2_b(0); // byte_28827
    v2gs(s).scratch_348(0); // word_28828
}

// sub_137f1: init velocity tables — clear all object velocity fields
// sub_137f1: clear object table slots — exact replica.
// si=0..0x26 (20 objects, fixed range 0x28): [si+0x1355]=0 (code_seg free),
// [si+0x1A0D]=0xFFFF (anim frame ptr none)
static void v2_clear_obj_slots_137f1(uint8_t* s) {
    for (uint16_t si = 0; si != 0x28; si += 2) {
        ObjMem{s, (uint16_t)(si)}.w16(OBJ_CODE_SEG, 0);      // code_seg = 0 (inactive)
        ObjMem{s, (uint16_t)(si)}.w16(OBJ_ANIM_PC, 0xFFFF);  // anim frame ptr = none
    }
}

// sub_12fb3: clear the FIRST 0x80 sprite-flag slots (ds:0x44D..0x54D)
static void v2_clear_sprite_res_12fb3(uint8_t* s) {
    for (uint16_t si = 0; si < 0x100; si += 2) {
        ObjMem{s, (uint16_t)(si)}.w16(OBJ_SPRITE_FLAGS, 0); // clear sprite flags
    }
    v2_gs_evac_mirror_span(s, OBJ_SPRITE_FLAGS, 0x100);
}

// sub_11439: init word_3287C rendering flag
// sub_11439: init render flag + first page flip.
// if !(byte_2AAAF & 0x42): call sub_16ded (VGA tile row rendering)
// then jmp sub_16775 (page flip — tail call)
static void v2_render_flag_init_11439(uint8_t* s) {
    if (!(v2gs(s).level_flags_b() & 0x42)) {
        v2_vga_band_16ded(s);                // CALL sub_16DED (extracted, unit 136)
    }
    // jmp sub_16775: page flip (tail call)
    v2_page_flip_16775(s);
}

// sub_1167a: sprite resource loading from level data.
// Reads chunk IDs from spawn table, decompresses into sprite segment, fills resource table.
static uint16_t v2_load_sprites_1167a(uint8_t* s, uint16_t di) {
    // Init sprite shadow base from current sprite segment.
    uint16_t spr_seg = v2gs(s).seg_sprite();
    static uint16_t prev_spr_seg = 0;
    if (spr_seg && spr_seg != prev_spr_seg) {
        printf("V2-SPRSEG: sprite segment changed 0x%04X → 0x%04X\n", prev_spr_seg, spr_seg);
        prev_spr_seg = spr_seg;
    }
    if (spr_seg) {
        v2_sprite_shadow_base = (uint32_t)spr_seg << 4;
        v2_sprite_shadow_active = true;
    }
    uint16_t si = 0;
    uint16_t bx = 0; // offset within sprite segment
    v2_sprite_loaded_end = 0;   // this level's banks: where they end in the segment (engine/memory.h)
    while (true) {
        uint16_t chunk_id = *(uint16_t*)(s + di + DS_SPAWN_TABLE);
        if (chunk_id == 0xFFFF) { di += 2; break; }
        // Store chunk_id in resource table
        v2gs(s).sprite_res_id_at((uint16_t)(si), chunk_id);
        // Store sprite base (bx + 1) in resource table
        v2gs(s).sprite_res_base_at((uint16_t)(si), (uint16_t)(bx + 1));
        // Decompress chunk into sprite shadow buffer at offset bx.
        // Original: es = word_2B353 (ds:0x2E73 = sprite segment), di = bx.
        // For v2: decompress into v2_sprite_shadow linear buffer.
        uint32_t dest_sz = v2_read_chunk(chunk_id, v2_sprite_shadow + bx, V2_SPRITE_SHADOW_SIZE - bx, s);
        // Stage 5.1 tail: bank layout record for the sprite-usage trace.
        {
            static FILE* _st2 = nullptr; static int _st2s = -1;
            if (_st2s < 0) { const char* e = getenv("V2_SPRITE_TRACE");
                _st2s = (e && *e) ? 1 : 0; if (_st2s) _st2 = fopen(e, "a"); }
            if (_st2s && _st2) {
                fprintf(_st2, "T %04X %04X %u\n", chunk_id, (uint16_t)(bx + 1), dest_sz);
                fflush(_st2);
            }
        }
        printf("V2-SPRINIT: chunk=%d bx=%04x decompressed=%d first4=%02x%02x%02x%02x\n",
               chunk_id, bx, dest_sz,
               v2_sprite_shadow[bx], v2_sprite_shadow[bx+1],
               v2_sprite_shadow[bx+2], v2_sprite_shadow[bx+3]);
        if ((uint32_t)bx + dest_sz > v2_sprite_loaded_end) v2_sprite_loaded_end = (uint32_t)bx + dest_sz;
        bx += (uint16_t)dest_sz;
        di += 6;
        si += 2;
    }
    return di;
}

// sub_116ae: animation bytecode loading from level data.
// Decompresses animation chunks into CHUNK BUFFER (ds:0x2E77), NOT animation data (ds:0x2E67).
// dword_2B359 (ds:0x2E79:0x2E7B) tracks write position as far pointer within chunk buffer.
// Stores chunk table at ds:0x124D, buffer addresses at ds:0x126D/0x128D.
static uint16_t v2_load_anims_116ae(uint8_t* s, uint16_t di) {
    uint16_t si = 0;
    // Chunk buffer base segment for linear offset calculation
    uint16_t chunk_base_seg = v2gs(s).seg_chunk();
    while (true) {
        uint16_t chunk_id = *(uint16_t*)(s + di + DS_SPAWN_TABLE);
        if (chunk_id == 0xFFFF) break;
        v2gs(s).anim_chunk_ids_at((uint16_t)(si), chunk_id);
        // les di, dword_2B359: load es:di from animation buffer pointer
        uint16_t buf_di = v2gs(s).anim_ptr_lo();  // offset
        uint16_t buf_es = v2gs(s).anim_ptr_hi();  // segment
        v2gs(s).anim_chunk_off_at((uint16_t)(si), buf_di);       // store buffer offset
        v2gs(s).anim_chunk_seg_at((uint16_t)(si), buf_es);       // store buffer segment
        // Decompress into chunk buffer shadow at linear offset from chunk buffer base
        uint32_t linear = ((uint32_t)buf_es << 4) + buf_di;
        uint32_t chunk_base = (uint32_t)chunk_base_seg << 4;
        uint32_t buf_offset = linear - chunk_base;
        if (buf_offset < V2_CHUNK_SHADOW_SIZE) {
            uint32_t sz = v2_read_chunk(chunk_id, v2_vm_shadow_chunk + buf_offset,
                                        V2_CHUNK_SHADOW_SIZE - buf_offset, s);
            // sub_10E85: normalize es:di past decompressed data
            // es = es + (di >> 4) + 1, di = 0
            uint16_t di_after = (uint16_t)(buf_di + (uint16_t)sz);
            uint16_t new_es = buf_es + (di_after >> 4) + 1;
            v2gs(s).anim_ptr_hi(new_es);  // segment
            v2gs(s).anim_ptr_lo(0);        // offset = 0
        }
        di += 5;
        si += 2;
    }
    return di; // orig RETNs with di pointing AT 0xFFFF sentinel (no advance)
}

// sub_11397: init collision type lookup from level table.
// Does NOT use di passthrough — reads from word_2AAAB (ds:0x25CB).
static void v2_collision_lut_init_11397(uint8_t* s) {
    uint16_t di_val = v2gs(s).level_load_aux(); // word_2AAAB
    v2gs(s).pan_x(*(uint16_t*)(s + (uint16_t)(di_val - 0x7AC2)) & 0xFF); // word_28886
    v2gs(s).pan_y(*(uint16_t*)(s + (uint16_t)(di_val - 0x7ABC)) & 0xFF); // word_28888
}

// sub_11446 (seg000 2713-2830): spawn the level's starting objects by game
// mode byte_2AA9A:
//   0        — normal gameplay: spawn the single stored object, scan-start=2;
//   2 / 4 / 5 — scripted trios: sub_11569 with position-table 0x8508 / 0x851A
//              / 0x852C;
//   0x10 / * — three vikings spread around the spawn point: X ±0x20/±0x40 by
//              anim hflip bit6, Y offsets 0xFFF0/0xFFF8 (mode 0x10) or 0/0
//              (default; orig PUSHes both then POPs — LIFO: second push is
//              popped for the SECOND viking).
// All non-0 modes share the loc_1154A tail: portrait/sound state → viking
// rows, scan-start=6, prev-viking=0xFFFF.
static void v2_game_mode_init_11446(uint8_t* s) {
    v2gs(s).obj_scan_start(0);                 // 2713 word_2881C = 0
    uint16_t mode = v2gs(s).active_vk_sel_b() & 0xFF;              // 2714-2715 byte_2AA9A
    { // V2_VIK_DBG forensics (scene trio)
        static int vd = -1;
        if (vd < 0) { const char* e = getenv("V2_VIK_DBG"); vd = (e && *e=='1') ? 1 : 0; }
        if (vd) {
            // v2_dbg_pre_vm_iter: engine/loop.h
            fprintf(stderr, "VIKDBG f%d MODE-INIT level=%d mode=%02X spawn=(%d,%d) code=%04X anim=%04X pool0=%04X\n",
                    v2_dbg_pre_vm_iter, v2gs(s).level(), mode,
                    (int16_t)v2gs(s).spawn_x(), (int16_t)v2gs(s).spawn_y(),
                    v2gs(s).spawn_code(), v2gs(s).spawn_anim(), v2gs(s).spawn_pool0());
        }
    }
    if (mode == 0) {
        // loc_1146A (2729-2741): normal gameplay — single spawn, early RETN.
        v2gs(s).spawn_pool_sel(v2gs(s).spawn_pool0());
        v2gs(s).text_col(v2gs(s).spawn_x());
        v2gs(s).text_row(v2gs(s).spawn_y());
        v2gs(s).cur_obj(0xFFFF);
        v2_spawn_object_13809(s, v2gs(s).spawn_code(), 0xFFFF, v2gs(s).spawn_anim());
        v2gs(s).obj_scan_start(2);             // 2740
        return;                                              // 2741 RETN
    }
    if (mode == 2 || mode == 4 || mode == 5) {
        // loc_11496/1149F/114A8 (2745-2759): table-driven viking trio.
        uint16_t table = (mode == 2) ? 0x8508 : (mode == 4) ? 0x851A : 0x852C;
        v2_spawn_vikings_11569(s, table);
    } else {
        // loc_114B1/114B9 → loc_114BD (2763-2830): three vikings around the
        // spawn point. Y offsets are PUSHed 0xFFF8,0xFFF0 for mode 0x10
        // (LIFO: first POP = 0xFFF0 → second viking) or 0,0 otherwise.
        uint16_t y_off_2, y_off_3;
        if (mode == 0x10) { y_off_3 = 0xFFF8; y_off_2 = 0xFFF0; }
        else              { y_off_3 = 0;      y_off_2 = 0;      }
        // First viking (code_seg = 1) at the base position (2773-2783).
        v2gs(s).spawn_pool_sel(v2gs(s).spawn_pool0());
        v2gs(s).text_col(v2gs(s).spawn_x());
        v2gs(s).text_row(v2gs(s).spawn_y());
        v2gs(s).cur_obj(0xFFFF);
        v2_spawn_object_13809(s, 1, 0xFFFF, v2gs(s).spawn_anim());
        // Second viking (code_seg = 0): X ±0x20 by anim bit6, Y + y_off_2
        // (2784-2804).
        uint16_t base_x = v2gs(s).spawn_x();
        if (v2gs(s).spawn_anim() & 0x40)
            v2gs(s).text_col(base_x + 0x20);
        else
            v2gs(s).text_col(base_x - 0x20);
        v2gs(s).text_row(y_off_2 + v2gs(s).spawn_y());
        v2gs(s).cur_obj(0xFFFF);
        v2_spawn_object_13809(s, 0, 0xFFFF, v2gs(s).spawn_anim());
        // Third viking (code_seg = 2): X ±0x40, Y + y_off_3 (2805-2830,
        // orig tail-jumps into sub_13809).
        if (v2gs(s).spawn_anim() & 0x40)
            v2gs(s).text_col(base_x + 0x40);
        else
            v2gs(s).text_col(base_x - 0x40);
        v2gs(s).text_row(y_off_3 + v2gs(s).spawn_y());
        v2gs(s).cur_obj(0xFFFF);
        v2_spawn_object_13809(s, 2, 0xFFFF, v2gs(s).spawn_anim());
    }
    // loc_1154A: portrait/sound state → viking rows, mode 6.
    // (VIK_PORTRAIT aliases the OBJ_RES_HANDLE column of viking row 0 —
    // write through ObjMem so the stage-4 evac mirror stays in sync; the
    // raw-pointer store here tripped the STRICT gate the first time a
    // scene ran the sel=6 head path, hw-watchpoint-proven.)
    ObjMem{s, 0}.w16(OBJ_RES_HANDLE, v2gs(s).portrait_prev(0)); // word_29A8D = word_28903 (dst = viking-row object column)
    v2gs(s).vk_portrait_snd_2(v2gs(s).portrait_snd_2()); // word_29A8F = word_28905
    v2gs(s).vk_portrait_snd_3(v2gs(s).portrait_snd_3()); // word_29A91 = word_28907
    v2gs(s).obj_scan_start(6);    // word_2881C
    v2gs(s).prev_viking(0xFFFF); // word_288A4
}

// sub_112ae: init vikings from level spawn table extension.
// Entry format: chunk_id (word) + type (byte, read as word & 0xFF) = 3 bytes per entry.
// Decompresses chunk into DS at type*3 + 0x7F02.
static uint16_t v2_load_viking_cfg_112ae(uint8_t* s, uint16_t di_start) {
    uint16_t di = di_start;
    while (true) {
        uint16_t chunk_id = *(uint16_t*)(s + (uint16_t)(di + DS_SPAWN_TABLE));   // 16-bit wrap
        if (chunk_id == 0xFFFF) break;
        uint16_t type_val = *(uint16_t*)(s + (uint16_t)(di + 2) + DS_SPAWN_TABLE) & 0xFF;
        uint16_t dest_off = type_val * 3 + DS_PAL_SRC;
        { uint32_t _lsz = v2_read_chunk(chunk_id, s + dest_off, 0x10000 - dest_off, s);  // ds_ctx: header 2BB4/2BBC (class #22)
          v2_gs_evac_mirror_span(s, dest_off, _lsz); }
        di += 3;
    }
    // loc_112da: palette clearing + state copy (falls through from loop end)
    // Clear 15 palette dwords at step 0x30 starting at ds:0x7F32, mask 0xFF000000
    uint32_t mask = 0xFF000000;
    for (int i = 0; i < 15; i++) {
        uint16_t addr = 0x7F32 + i * 0x30;
        *(uint32_t*)(s + addr) &= mask;
        v2_gs_evac_mirror_span(s, addr, 4);  // stage-4 bridge
    }
    // Copy word_303EB → word_2AA88, byte_303ED → byte_2AA8A
    // intentional RAW word read: the orig grabs the DAC R+G byte pair as
    // one word ([7F0B] word view); the fields are byte-typed (dac_r/dac_g),
    // so a view call would hide the pairing. (phase-9 reviewed, kept raw)
    v2gs(s).dac_r_save_w(*(uint16_t*)(s + DS_DAC_R));
    v2gs(s).dac_b_save_b(v2gs(s).pal_src_bytes()[DS_DAC_B - DS_PAL_SRC]);
    // jmp sub_10e99: palette color correction (copies 7F02 → 8202 with shading)
    v2_pal_correct_10e99(s);
    return di + 2;
}
uint16_t v2_fntest_call_sub_112ae(uint8_t* test_shadow, uint16_t di) {
    return v2_load_viking_cfg_112ae(test_shadow, di);
}

// Units 70/71: sub_1167a / sub_116ae segment-loader loops. Unit images point
// ds:0x2E73 at the FT dest zone — snapshot the sprite-shadow channel state so
// a selftest run can't disturb live resolve state.
uint16_t v2_fntest_call_sub_1167a(uint8_t* test_shadow, uint16_t di) {
    uint32_t save_base = v2_sprite_shadow_base;
    bool save_act = v2_sprite_shadow_active;
    uint32_t save_end = v2_sprite_loaded_end;
    uint16_t r = v2_load_sprites_1167a(test_shadow, di);
    v2_sprite_shadow_base = save_base;
    v2_sprite_shadow_active = save_act;
    v2_sprite_loaded_end = save_end;
    return r;
}
uint16_t v2_fntest_call_sub_116ae(uint8_t* test_shadow, uint16_t di) {
    return v2_load_anims_116ae(test_shadow, di);
}

// sub_116e3: init level descriptor. Sets transition mode based on level number.
// sub_12ce4: viking health init. Exact replica.
void v2_viking_health_init_12ce4(uint8_t* s) {
    v2_cc_v2_hit(CC_12CE4);   // M1 wave-2 (#65)
    { static int _n = 0; if (++_n <= 8)   // capped: selftest calls this thousands of times
        fprintf(stderr, "V2-12CE4: called, 0x423 before=%02X\n", s[(DS_PORTRAIT_PREV)]); }
    v2gs(s).hud_sel(0, 0);
    v2gs(s).hud_sel(1, 0);
    v2gs(s).hud_sel(2, 0);
    for (uint16_t si = 0; si < 0x18; si += 2)
        v2gs(s).hud_items_at((uint16_t)(si), 0);
    v2gs(s).portrait_prev(0, 6);
    v2gs(s).portrait_snd_2(6);
    v2gs(s).portrait_snd_3(6);
    v2gs(s).portrait_snd(0, 0);
    v2gs(s).hud_scratch_42b(0);
    v2gs(s).hud_scratch_42d(0);
}

// sub_116E3 (seg000 3005-3075): level-descriptor init at level (re)start.
// Resets the RNG timer and the 3CE/3D0 scratch pair, then routes by state:
//   password levels 0x2D-0x2F or mode 1     → transition path;
//   mode 0x8002                             → sub_12CE4 (health init) only;
//   mode 0x8001                             → clear the 0x800-word object
//                                             queue at ds:2191;
//   any other mode                          → mode:=0.
// Transition path (loc_11733): flag 398:=1, mode:=0x8000, pick the text
// chunk (0x2B → 0x1BB; 0x2C-0x2F → 0x1BC; else the [si+2B66]/[si+2B74]
// transition tables also retarget the level), load it at ds:2193 and
// tail-jump into sub_12CE4.

static void v2_level_desc_init_116e3(uint8_t* s) {
    v2gs(s).rng_timer(0x1E);    // 3005 word_28832
    v2gs(s).scratch_3ce(0);     // 3006 word_288AE
    v2gs(s).scratch_3d0(0);     // 3007 word_288B0
    uint16_t level = v2gs(s).level_load();              // 3008 word_2AAA9
    bool transition = (level == 0x2D || level == 0x2E || level == 0x2F); // 3009-3014
    if (!transition) {
        uint16_t ac = v2gs(s).game_mode_ac();           // 3015 word_288AC
        // UX stage 1 (#113 interludes): an LVX demo scene that just ENDED
        // (D8's 0F, or its own timer) still carries the attract mode word
        // 0x8000 here; the canonical branch below would then chain it like
        // the attract demo (mode stays 0x8000, the next level's "demo
        // chunk" is picked from the transition tables — a world level has
        // none, the queue turns to garbage: level 4 auto-advanced to 5,
        // level 33 tripped a ch6/7 FATAL from stray "held" input — seen
        // live). A finished world-entry scene hands over to NORMAL play:
        // mode 0, then the else-branch decides for the incoming level
        // (which re-arms only if IT is another LVX demo slot). ds:25AD is
        // still the scene here (the reload updates it later); canonical
        // slots have no demo_cid and never take this line.
        if (ac == 0x8000 && v2_lvx_demo_cid(v2gs(s).level())) {
            v2gs(s).game_mode_ac(0);
            ac = 0;
        }
        if (ac == 1) {                                             // 3016-3017
            transition = true;
        } else if (ac == 0x8002) {
            // 3018-3019 → loc_11780: jmp sub_12CE4 (tail call).
            v2_viking_health_init_12ce4(s);
            return;
        } else if (ac == 0x8001) {
            // loc_11720 (3027-3034): clear 0x800 words at ds:2191.
            for (uint16_t di = 0; di < 0x800; di += 2)
                v2gs(s).obj_queue_head_at((uint16_t)(di), 0);
            return;
        } else {
            // #113 demo interludes: an LVX slot carrying a demo stream arms
            // the CANONICAL transition machinery with its own chunk — the
            // exact attract-demo path below (398=1, ac=0x8000, queue head 2,
            // RLE stream at ds:2193, 12ce4 tail), only the chunk id differs.
            // Canonical slots never reach here with a demo_cid (count 0).
            uint16_t dc = v2_lvx_demo_cid(level);
            if (dc) {
                v2gs(s).coll_state_398(1);
                v2gs(s).game_mode_ac(0x8000);
                v2gs(s).obj_queue_head(2);
                { uint32_t _lsz = v2_read_chunk(dc, s + 0x2193, 0x10000 - 0x2193, s);
                  v2_gs_evac_mirror_span(s, 0x2193, _lsz); }
                v2_viking_health_init_12ce4(s);
                return;
            }
            v2gs(s).game_mode_ac(0);                 // 3022-3023
            return;
        }
    }
    // loc_11733 (3039-3075): transition state + text chunk load.
    v2gs(s).coll_state_398(1);                       // 3039 word_28878
    v2gs(s).game_mode_ac(0x8000);                    // 3040
    level = v2gs(s).level_load();                       // 3041 reload
    uint16_t chunk;
    if (level == 0x2B) {                                           // 3042-3043
        chunk = 0x1BB;                                             // 3060
    } else if (level >= 0x2C && level <= 0x2F) {                   // 3044-3051
        chunk = 0x1BC;                                             // 3066
    } else {
        // Transition tables (3052-3055): also retargets the level.
        uint16_t si = v2gs(s).hud_sel_si();             // word_288B4
        v2gs(s).level_load(*(uint16_t*)(s + (uint16_t)(si + DS_TRANSITION_LEVEL_TBL)));  // 16-bit wrap
        chunk = *(uint16_t*)(s + (uint16_t)(si + DS_TRANSITION_CHUNK_TBL));                            // 16-bit wrap
    }
    // loc_11774 (3070-3072): load the transition chunk at ds:2193.
    v2gs(s).obj_queue_head(2);                       // word_2A671
    { uint32_t _lsz = v2_read_chunk(chunk, s + 0x2193, 0x10000 - 0x2193, s);
      v2_gs_evac_mirror_span(s, 0x2193, _lsz); }
    v2_viking_health_init_12ce4(s);                                // 3075 jmp sub_12CE4
}

// #112 tail: the transpiled gen-code (#96) bakes template bytecode constants
// into C. A modded template chunk (e.g. the SMD-scene ladder patch in 1C6)
// would silently execute canon constants — detect it when the template is
// (re)loaded and route that world through the classic interpreter instead.
// Canon FNV-1a over the six template chunks' decompressed payloads
// (assets == DATA.DAT stream, round-trip-judged in stage 5).
bool v2_gen_tmpl_dirty = false;
static void v2_load_template(uint8_t* shadow);
static void v2_load_level_data(uint8_t* shadow);

// sub_115d2 (eips 0x15D2..0x1677): first game-loop frame of a freshly loaded
// level — sub_12345 input clear, ONE VM pass (sub_14207), then four render
// sub-frames with five page flips (PF5 = the orig tail JMP sub_16775).
// Matches the VGA triple-buffer model: each page gets one render pass.
// SF1: post-VM chain + PF1 + render + PF2; SF2: 15530+10704+12fcb + render
// + PF3; SF3: 10753+13c0c+12fd0+11792 + render + PF4; SF4: render + PF5.
static void v2_level_init_render_115d2(uint8_t* s) {
    // ====== SUB-FRAME 1: VM + full post-VM processing ======
    // sub_12345: clear input only (NOT the full sub_12352..sub_10138 chain!)
    v2_input_clear_12345(s);
    // sub_14207: VM execution — runs ONCE for the entire sub_115d2 call
    v2_vm_pass_14207(s);   // extracted exact sweep (live [372]/[376] re-reads)
    // PSNAP compare: at this point v2 has finished SF1 main VM. Should match
    // orig snap[T_SF1_VM_END] taken at orig sub_115d2 eip 0x15D5 (after sub_14207).
    v2_compare_phase_snap(V2_PSNAP_T_SF1_VM_END, "v2_level_init_render_115d2 SF1 post-VM");
    // sub_1386b..sub_13916: physics, collision, spawn.
    // #88: flag the transition path so the MAIN_AFTER_* snap compares inside
    // are skipped (they would pair against frame-head snaps of a different
    // execution point); the T_SF* series around this call keeps the coverage.
    v2_in_115d2_transition_render = true;
    v2_game_loop_post_vm(s);
    v2_in_115d2_transition_render = false;
    // sub_12fc6: sub-sprite position delta type 0
    // MUST be called — updates sub-sprite X/Y from world position deltas.
    // Exact same function as in game loop RENDER1 phase.
    v2_subsprite_walk_12fc6(s);
    // PSNAP compare: v2 has finished SF1 post-VM (sub_1386b..sub_1064b + sub_12fc6).
    // Should match orig snap[T_SF1_POSTVM_END] at eip 0x15E7.
    v2_compare_phase_snap(V2_PSNAP_T_SF1_POSTVM_END, "v2_level_init_render_115d2 SF1 post-postvm");
    // sub_16775: PAGE FLIP 1 (eip 0x15EA — one call only)
    v2_page_flip_16775(s);
    // PSNAP compare: after PF1.
    v2_compare_phase_snap(V2_PSNAP_T_SF1_PF1_END, "v2_level_init_render_115d2 SF1 post-PF1");
    v2_vsync_wait_10130(s); // sub_10130: VGA vsync wait
    // CALLF sub_1DE05
    v2_bg_latch_1DE05(s);
    // sub_1de05_dirty_update_position(NULL); // seg003 recreated
    // sub_1c8f1_door_rendering_with_state(_state); // seg003 recreated
    // sub_165aa + sub_16661: despawn + scroll tracking. №55: orig sub_115d2
    // never calls sub_1406d (its only sites are eip 0x5C/0x91/0x1BEB) —
    // skip the anim queue on all four SF blocks.
    v2_game_loop_post_render(s, /*include_anim_queue=*/false);
    // CALLF sub_1DD9C (1st DD9C in sub_115d2)
    v2_late_sprites_1DD9C(s);
    // m2c-inline at the orig CALLF site: v2_draw_flagged_tiles BEFORE the
    // scan (the scan clears bit 0 — drawing must read the flags first).
    // (#84 unit sub_115d2 finding: all four SF blocks missed this pair.)
    // (#83) shadow-VGA of the 1C8F1 draw half lives INSIDE the scan below
    // (v2_masked_tile_1C939 per word, orig interleaved order).
    v2_draw_flagged_tiles(v2_current_ds_val);
    // MOV ax, 0FFFEh; CALLF sub_1C8F1 — flagged tile FS update (clears bit 0)
    v2_dirty_tile_scan_1C8F1(s, 0xFFFE);

    // ====== SUB-FRAME 2: collision pass 2 + scroll apply 1 ======
    // sub_16775: PAGE FLIP 2
    v2_page_flip_16775(s);
    // PSNAP compare: after PF2 (eip 0x1608).
    v2_compare_phase_snap(V2_PSNAP_T_SF1_PF2_END, "v2_level_init_render_115d2 SF1 post-PF2");
    // sub_15530: collision detection pass 2 (ds:0x390 = 0xFFFF)
    v2_coll_sweep_15530(s);
    // sub_10704: apply pending scroll, step 1 (speed table 0x2B82) — consolidated into v2_scroll_step1_10704
    // (v2_scroll_apply + the v2_scroll_left_17496 mover family; lambdas removed)
    v2_scroll_step1_10704(s);
    // sub_12fcb: sub-sprite position delta type 1
    v2_subsprite_walk_12fcb(s);
    // sub_10130 (orig 2907, ONE call — a duplicated second call was
    // removed in phase C: with [A39C] already 0 it was a no-op).
    v2_vsync_wait_10130(s);
    v2_bg_latch_1DE05(s);
    // sub_165aa + sub_16661: despawn + scroll tracking. №55: orig sub_115d2
    // never calls sub_1406d (its only sites are eip 0x5C/0x91/0x1BEB) —
    // skip the anim queue on all four SF blocks.
    v2_game_loop_post_render(s, /*include_anim_queue=*/false);
    // CALLF sub_1DD9C (line 2911 in original)
    v2_late_sprites_1DD9C(s);
    // m2c-inline at the orig CALLF site: v2_draw_flagged_tiles BEFORE the
    // scan (the scan clears bit 0 — drawing must read the flags first).
    // (#84 unit sub_115d2 finding: all four SF blocks missed this pair.)
    // (#83) shadow-VGA of the 1C8F1 draw half lives INSIDE the scan below
    // (v2_masked_tile_1C939 per word, orig interleaved order).
    v2_draw_flagged_tiles(v2_current_ds_val);
    // MOV ax, 0FFFEh; CALLF sub_1C8F1 — flagged tile FS update (clears bit 0)
    v2_dirty_tile_scan_1C8F1(s, 0xFFFE);

    // ====== SUB-FRAME 3: scroll apply 2 + viewport bounds + HUD ======
    // sub_16775: PAGE FLIP 3
    v2_page_flip_16775(s);
    // PSNAP compare: after PF3 (eip 0x162F = end of SF2).
    v2_compare_phase_snap(V2_PSNAP_T_SF2_PF_END, "v2_level_init_render_115d2 SF2 post-PF");
    // sub_10753: apply pending scroll, step 2 — lookup at ds:[si*2 + 0x2B80]
    v2_scroll_step2_10753(s); // sub_10753 (consolidated)

    // sub_13c0c: viewport bounds update + object visibility marking.
    // Consolidated: this was one of two correct inline copies while
    // v2_despawn_bounds_13c0c itself was dead code with a Y-clamp bug (0x3A from
    // raw). Single implementation now, covered by FNSELFTEST.
    v2_despawn_bounds_13c0c(s);
    // sub_12fd0: sub-sprite position delta type 2
    v2_subsprite_walk_12fd0(s);
    // sub_11792: per-frame HUD update — 120ff → 12199 → loc_1205B →
    // 11b0b behind the [25CF]&1 && level!=0x2C gate. №54: the former
    // inline copy here skipped sub_12199 entirely (its "rendering
    // only" claim was false — 12199 writes prev-slots + inherits the
    // 120d1 DI clobber) and skipped the 1183d old-slot redraw inside
    // loc_1205B. The extracted mirror does all of it.
    v2_hud_update_11792(s);
    // sub_10130 (orig 2919): vsync wait — was MISSING in v2 SF3
    // (the SF2 duplicate call masked the count; phase C restored the
    // orig per-sub-frame placement).
    v2_vsync_wait_10130(s);
    // CALLF sub_1DE05 (PASS 3)
    v2_bg_latch_1DE05(s);
    // sub_165aa + sub_16661: despawn + scroll tracking. №55: orig sub_115d2
    // never calls sub_1406d (its only sites are eip 0x5C/0x91/0x1BEB) —
    // skip the anim queue on all four SF blocks.
    v2_game_loop_post_render(s, /*include_anim_queue=*/false);
    // CALLF sub_1DD9C
    v2_late_sprites_1DD9C(s);
    // CALLF sub_1dd9c; // seg003: sprite render — v2 full-frame
    // m2c-inline at the orig CALLF site: v2_draw_flagged_tiles BEFORE the
    // scan (the scan clears bit 0 — drawing must read the flags first).
    // (#84 unit sub_115d2 finding: all four SF blocks missed this pair.)
    // (#83) shadow-VGA of the 1C8F1 draw half lives INSIDE the scan below
    // (v2_masked_tile_1C939 per word, orig interleaved order).
    v2_draw_flagged_tiles(v2_current_ds_val);
    // MOV ax, 0FFFEh; CALLF sub_1C8F1 — flagged tile FS update (clears bit 0)
    v2_dirty_tile_scan_1C8F1(s, 0xFFFE);
    // sub_16775: PAGE FLIP 4
    v2_page_flip_16775(s);
    // PSNAP compare: after PF4 (eip 0x1659 = end of SF3).
    v2_compare_phase_snap(V2_PSNAP_T_SF3_PF_END, "v2_level_init_render_115d2 SF3 post-PF");
    // After sub_115d2: 4th post-render block (eip 0x165C..0x1677)
    // sub_10130 (orig 2927): vsync wait — was MISSING in v2 SF4 (see SF3).
    v2_vsync_wait_10130(s);
    // CALLF sub_1DE05 (4th)
    v2_bg_latch_1DE05(s);
    // sub_1de05_dirty_update_position(NULL); // seg003 recreated
    // sub_1c8f1_door_rendering_with_state(_state); // seg003 recreated
    // sub_165aa + sub_16661 (№55: no sub_1406d — see SF1 note):
    v2_game_loop_post_render(s, /*include_anim_queue=*/false);
    // CALLF sub_1DD9C
    v2_late_sprites_1DD9C(s);
    // CALLF sub_1dd9c; // seg003: sprite render — v2 full-frame
    // m2c-inline at the orig CALLF site: v2_draw_flagged_tiles BEFORE the
    // scan (the scan clears bit 0 — drawing must read the flags first).
    // (#84 unit sub_115d2 finding: all four SF blocks missed this pair.)
    // (#83) shadow-VGA of the 1C8F1 draw half lives INSIDE the scan below
    // (v2_masked_tile_1C939 per word, orig interleaved order).
    v2_draw_flagged_tiles(v2_current_ds_val);
    // MOV ax, 0FFFEh; CALLF sub_1C8F1 — flagged tile FS update (clears bit 0)
    v2_dirty_tile_scan_1C8F1(s, 0xFFFE);
    v2_page_flip_16775(s); // PAGE FLIP 5 (tail jmp sub_16775 at eip 0x1677)
    // PSNAP compare: SF4 final flush (eip 0x1677).
    v2_compare_phase_snap(V2_PSNAP_T_SF4_END, "v2_level_init_render_115d2 SF4 final");
}

void v2_load_level_11080(uint8_t* s) {
    // Invalidate cross-scenario snapshots: when sub_11080 runs (level transition),
    // orig main loop is bypassed, so the orig_post_vm_entry snapshot from a previous
    // frame's main loop becomes invalid for comparison against v2_level_init_render_115d2 internal
    // state. Without this, _postvm_diverge_trap(\"entry\") fires false-positive diffs
    // (e.g. addr=0x14E4 cross-scenario). Re-enabled when next main-loop sub_1386b runs.
    v2_invalidate_postvm_snaps();
    // Clear game state variables (20+ words)
    v2gs(s).transition(0); // word_2880F
    v2gs(s).scroll_lock_x(0); // word_28874
    v2gs(s).scroll_lock_y(0); // word_28876
    v2gs(s).obj_count(0); // word_28852 (table end — will be set by object creation)
    v2gs(s).cmd_read(0); // word_2B044
    v2gs(s).cmd_write(0); // word_2A66F
    v2gs(s).glyph_dirty_b(0);                // byte_31A4B
    v2gs(s).shake_src_x(0); // word_2887A
    v2gs(s).shake_src_y(0); // word_2887C
    v2gs(s).shake_gate_x(0); // word_28882
    v2gs(s).shake_gate_y(0); // word_28884
    v2gs(s).scratch_3d6(0); // word_288B6
    v2gs(s).coll_state_398(0); // word_28878
    v2gs(s).coll_state_392(0); // word_28872
    v2gs(s).scratch_348(0); // word_28828
    v2gs(s).counter_8734(0); // word_30C14
    v2gs(s).blink_counter(0); // word_288A6
    v2gs(s).input_accum(0); // word_30BBE
    v2gs(s).input_joy(0); // word_30BBC
    // Mirror orig sub_11080 word_30bbe clear (eip 0x10E5) on input_keys/input_keys_v2.
    // These are m2c port SDL adapter held-state trackers — not present in orig DOS,
    // but used by v2_input_intro_mask. Without this sync, held key across level
    // transition leaks into v2_read_input_12352_iter via input_keys → dialog cmd 4 wait
    // sees ax=0x8000 → edge fires on first iter → dialog auto-dismiss.
    {
        __atomic_store_n(&input_keys, (uint16_t)0, __ATOMIC_RELAXED);
        __atomic_store_n(&input_keys_v2, (uint16_t)0, __ATOMIC_RELAXED);
    }
    v2gs(s).input_keys(0); // word_28896
    v2gs(s).input_edges(0); // word_28898

    // sub_10fa0: palette fade to black
    v2_pal_fade_seq_10fa0(s);
    // The old world's last flip was the fade-out's; every flip from here on (sub_115d2's five,
    // the fade-in's 71, the frame's own render1..3 — all under THIS frame's counter, since the
    // load runs inside PRE_VM and the loop returns to the VM of the same frame) shows the new
    // one: the presenter's cross-flip history starts over (engine/loop.h v2_world_gen; no page
    // flip lies between this point and sub_115d2's PF1). Without it the exact logical camera of
    // the new level's first sub-frames was the line from the previous screen's camera (the ring
    // entry of frame N-1) to the new one — the picture jumped and slid back at every level start.
    v2_world_gen++;
    // sub_17912: stop active sounds + clear DS slots.
    // 100% mirror of orig (vikings.exe_seg000.cpp:16304-16350) — per-slot SDL
    // stop_xmidi_external(handle) + DS FFFF clear. Both orig and v2 now execute
    // the same path (m2c port early-RETN bypass removed in seg000).
    fx::stop_all_sfx(s);
    // sub_12816: clear UI glyph list
    v2_glyph_list_clear_12816(s);

    // VGA page init
    v2gs(s).page_draw(0);    // word_317D7
    v2gs(s).page_shown(0x34); // word_317D9
    v2gs(s).page_bg(0x68); // word_317DB

    // Reset animation buffer pointer (dword_2B359) from initial values
    // Original: mov ax, word_2B355; mov dword_2B359, ax; mov ax, word_2B357; mov dword_2B359+2, ax
    v2gs(s).anim_ptr_lo(v2gs(s).anim_init_off()); // dword offset = initial offset (0)
    v2gs(s).anim_ptr_hi(v2gs(s).seg_chunk()); // dword segment = chunk buffer segment

    // sub_116e3: init level descriptor
    v2_level_desc_init_116e3(s);
    // sub_11784: init active viking
    v2_active_viking_init_11784(s);
    // sub_16880: clear VGA / render buffer
    v2_clear_pages_16880(s);
    // sub_111a1: clear sprite table
    v2_clear_sprite_table_111a1(s);
    // sub_11192: clear bit flags
    v2_clear_bit_flags_11192(s);

    // Save level number
    uint16_t old_level = v2gs(s).level(); // word_2AA8D
    v2gs(s).level_prev(old_level); // word_2AA8B = old
    uint16_t new_level = v2gs(s).level_load(); // word_2AAA9
    v2gs(s).level(new_level); // word_2AA8D = new

    // sub_111b1: template + level header load (NOT tile chunks — those come after sub_117ad)
    v2_load_template(s);
    // sub_111df: clear viking state
    v2_clear_viking_state_111df(s);
    // sub_12ce4: viking health init (if level != 0x25)
    if (new_level != 0x25)
        v2_viking_health_init_12ce4(s);

    // sub_117ad: HUD full reinit — [340]=2; gated on [25CF]&1: 10cd8(1,0) HUD
    // chunk load + 1200a → 1201d → 12034 (11b0b tail) → 120d1. Dedup: the
    // former inline copy here had missed the №46 chunk-header mirror into
    // ds:0x2BB4 that v2_load_chunk_10cd8 carries.
    v2_hud_full_reinit_117ad(s);

    // sub_11204: load level data chunks (tile graphics, tilemap, etc.)
    v2_load_level_data(s);

    // di passthrough chain — each function consumes part of spawn table extension:
    uint16_t di = v2_spawn_table_end_11383(s);       // find spawn table end
    di = v2_load_viking_cfg_112ae(s, di);            // init viking chunk data
    di = v2_hud_init_1133a(s, di);            // init HUD config
    di = v2_load_sprites_1167a(s, di);            // sprite resource loading (fills ds:0x12AD/0x12ED)
    di = v2_load_anims_116ae(s, di);            // animation segment init
    v2_collision_lut_init_11397(s);                      // collision type lookup (not from di chain)
    // sub_137f1: clear velocity tables
    v2_clear_obj_slots_137f1(s);
    // sub_12fb3: clear sprite resources (sprite flags) — dedup of an inline for
    v2_clear_sprite_res_12fb3(s);
    v2_game_mode_init_11446(s);                      // game mode init (not di chain)
    // sub_113b0: init scroll limits from map dimensions
    v2_scroll_limits_113b0(s);
    // sub_113d8: init viewport + scroll from viking position
    v2_viewport_init_113d8(s);
    // UX stage 1 (LVX_CAMLOCK): park + lock the camera of a full-screen
    // scene slot (no-op for every other level)
    v2_lvx_pin_camera(s);
    // sub_17749: music/sound init at level enter. Dispatches via off_3285A[ds:0x25B7 & 0xFF].
    v2_music_dispatch(s, 0x25B7);
    if (v2_snes_sound_enabled()) {                       // UX stage 10: the console's level-entry glue ($00:9BCC)
        v2_snes_sound_start();
        v2_snes_snd_set_music_on(v2gs(s).music_mute() == 0);
        v2_snes_snd_set_sfx_on(v2gs(s).sfx_mute() == 0);
        v2_snes_snd_level_start(new_level);
    }
    // sub_173c7: init scroll tracking
    v2_scroll_init_173c7(s);
    // FS compare with SNAPSHOT (taken right after orig sub_173c7, before game loop modifies it)
    if (v2_orig_fs_after_173c7_valid && new_level == 0x002B) {
        v2_orig_fs_after_173c7_valid = false;
        v2_judge_add(V2_JS_LEVEL_LOAD);
        uint16_t cols = v2gs(s).map_bp();
        uint16_t rows = v2gs(s).map_height();
        uint32_t fs_size = (uint32_t)cols * rows * 8;
        if (fs_size > 0x6000) fs_size = 0x6000;
        int d = 0;
        for (uint32_t i = 0; i < fs_size; i += 2) {
            uint16_t rv = *(uint16_t*)(v2_orig_fs_after_173c7 + i);
            uint16_t sv = *(uint16_t*)(v2_vm_shadow_fs + i);
            if (rv != sv) { if(d<10) { if(d==0) fprintf(stderr,"V2-FS-SNAP-173c7:\n");
                fprintf(stderr,"  FS[%04X]: snap=%04X v2=%04X\n",(uint16_t)i,rv,sv); } d++; }
        }
        fprintf(stderr,"V2-FS-SNAP-173c7: %d diffs\n",d);
    }
    // sub_11439: init word_3287C
    v2_render_flag_init_11439(s);
    // sub_13ba5: init permanent objects from spawn table
    v2_spawn_table_13ba5(s);
    // sub_13a0e: full viewport scan — create objects visible in initial viewport
    v2_spawn_visible_13a0e(s);

    // CALL sub_115d2 (orig eip 0x1189): first game-loop frame (extracted —
    // orig has it as a separate procedure; PSNAP T_SF1..T_SF4 compares live
    // inside).
    v2_level_init_render_115d2(s);
    // Verify sub_115d2 output: compare v2 shadow with orig snapshot
    if (v2_115d2_snapshot_valid) {
        v2_115d2_snapshot_valid = false; // one-shot
        v2_judge_add(V2_JS_LEVEL_LOAD);
        uint8_t* snap = v2_115d2_snapshot;
        int dc = 0;
        for (uint32_t i = 0; i < 0x10000 && dc < 20; i += 2) {
            if (v2_ds_hash_skip(i)) continue;  // centralized skip list
            uint16_t rv = *(uint16_t*)(snap + i), sv = *(uint16_t*)(s + i);
            if (rv != sv) {
                if (dc == 0) fprintf(stderr, "V2-115d2-VERIFY: level=%04X DIFFS:\n",
                    v2gs(s).level());
                fprintf(stderr, "  DS[%04X]: orig=%04X v2=%04X\n", (uint16_t)i, rv, sv);
                dc++;
            }
        }
        if (dc == 0) fprintf(stderr, "V2-115d2-VERIFY: level=%04X MATCH (0 diffs)\n",
            v2gs(s).level());
        else fprintf(stderr, "V2-115d2-VERIFY: %d diffs total\n", dc);
        fflush(stderr);
    }
    // UX stage 2: the parallax layer of this level (display lane; before the
    // fade-in so the first shown frame already carries it).
    v2_parallax_load(s);
    v2_pal_tick_reset();   // UX stage 1 tail: the console palette-tick accumulator (LVX_PALTICK3)
    // CALL sub_10f5d (orig eip 0x118C): palette fade-in (extracted).
    v2_pal_fade_in_10f5d(s);
    // JMP sub_12345 (orig eip 0x118F, tail): input state clear (extracted).
    v2_input_clear_12345(s);

    {
    fprintf(stderr, "V2: sub_11080 level init complete for level %d, pageflip_count=%d, 92F7=%04X 92F9=%04X 92FB=%04X\n",
        new_level, v2_pageflip_count,
        v2gs(s).page_draw(), v2gs(s).page_shown(), v2gs(s).page_bg()); }
    // B3: post-condition verify on input-layer state after v2_load_level_11080.
    // Two classes of fields:
    //   (a) Explicitly cleared by orig sub_11080 (verified seg000:3740-3741+10E5):
    //       0x86DE word_30bbe, 0x03B6 word_28896, 0x03B8 word_28898 → MUST = 0
    //   (b) NOT cleared by orig — orig leaves stale, overwritten by next sub_12352:
    //       0x03BA word_2889a → orig value is whatever sub_12352 last computed
    //       Compare v2 shadow vs real_ds for symmetry, NOT against expected=0.
    //   (c) m2c-port-specific SDL adapter held trackers:
    //       input_keys, input_keys_v2 → must be 0 (v2_load_level_11080 explicit sync)
    {
        struct { uint16_t off; const char* name; } cleared[] = {
            {0x86DE, "shadow_30bbe"},
            {0x03B6, "current_input"},
            {0x03B8, "edge_input"},
        };
        for (auto& c : cleared) {
            uint16_t v = *(uint16_t*)(s + c.off);
            if (v != 0) {
                static bool _logged[3] = {0};
                int idx = (&c - cleared);
                if (!_logged[idx]) {
                    _logged[idx] = true;
                    fprintf(stderr, "V2-INPUT-POST-11080: shadow[0x%04X] (%s) = 0x%04X (expected 0, orig clears here)\n",
                        c.off, c.name, v);
                }
            }
        }
        // 0x03BA: symmetric check vs real_ds (orig leaves stale, v2 must match).
        if (v2_vm_real_ds_ptr) {
            uint16_t s_3BA = v2gs(s).input_prev();
            uint16_t r_3BA = *(uint16_t*)(v2_vm_real_ds_ptr + 0x03BA);
            if (s_3BA != r_3BA) {
                static bool _logged_3ba = false;
                if (!_logged_3ba) {
                    _logged_3ba = true;
                    fprintf(stderr, "V2-INPUT-POST-11080: v2gs(shadow).input_prev_lobref()=0x%04X != real[0x03BA]=0x%04X (orig leaves stale, v2 should match)\n",
                        s_3BA, r_3BA);
                }
            }
        }
        uint16_t ik = __atomic_load_n(&input_keys, __ATOMIC_RELAXED);
        uint16_t ikv = __atomic_load_n(&input_keys_v2, __ATOMIC_RELAXED);
        if (ik != 0 || ikv != 0) {
            static bool _logged_ik = false;
            if (!_logged_ik) {
                _logged_ik = true;
                fprintf(stderr, "V2-INPUT-POST-11080: input_keys=0x%04X input_keys_v2=0x%04X (expected 0,0 — v2 SDL adapter sync)\n",
                    ik, ikv);
            }
        }
    }
}

// sub_111b1: load template chunk + level header chunk
static void v2_load_template(uint8_t* shadow) {
    uint16_t level = v2gs(shadow).level_load(); // word_2AAA9
    v2_current_level = level;
    uint16_t di_idx = level * 2;
    uint16_t level_chunk = *(uint16_t*)(shadow + (uint16_t)(di_idx - 0x6BF4));
    uint16_t template_chunk = *(uint16_t*)(shadow + (uint16_t)(di_idx - 0x6B94));
    // #104: LVX slots live past the 48-entry tables — their chunk ids come
    // from the trailer instead of the (out-of-range) table read above.
    if (const V2LvxEntry* lx = v2_lvx_find(level)) {
        level_chunk = lx->hdr_cid;
        template_chunk = lx->tmpl_cid;
    }
    // UX stage 7: with the SNES-balance option on, a canonical slot that has
    // an LVX_ALT record loads the SNES-variant head instead (the script, the
    // password and the progression stay the canonical ones)
    v2_options_ensure_loaded();
    if (v2_options.snes_balance.load()) {
        if (const V2LvxEntry* alt = v2_lvx_find_alt(level, LVX_ALT)) {
            level_chunk = alt->hdr_cid;
            fprintf(stderr, "V2-LVX-ALT: level %u -> SNES balance head %04X\n", level, level_chunk);
        }
    }
    // UX stage 9: the console finale — the SNES DE finale's BG2 dragon layer
    // and crowd on the PC concert (slot 0x2F), an LVX_CONSOLE variant head;
    // its LVX_TALL224 flag switches the view to the console's 224 rows
    v2_view_h_cur = 0xB0;
    v2_console_variant = false;
    // UX stage 1 (2026-09-06): an interlude scene carries LVX_TALL224 of its
    // own — the console's 224-row frame, with the room art the Genesis hides
    // under its lower window band (HInt 0x74B2) on show; same view machinery
    // as the console finale below
    if (const V2LvxEntry* lx = v2_lvx_find(level))
        if (lx->flags & LVX_TALL224) v2_view_h_cur = 224;
    if (v2_options.console_finale.load()) {
        if (const V2LvxEntry* alt = v2_lvx_find_alt(level, LVX_CONSOLE)) {
            level_chunk = alt->hdr_cid;
            v2_console_variant = true;
            if (alt->flags & LVX_TALL224) v2_view_h_cur = 224;
            // the variant's own script when the record names one: a copy of
            // the world script whose crowd class (4E) points at the converted
            // SNES crowd bank (16 frames) and whose crowd anim addresses those
            // frames on the PC's 72-byte units — the shared SNES/PC anim bytes
            // carry console OAM tile numbers (integrate_snes.finale_integrate)
            if (alt->tmpl_cid && alt->tmpl_cid != 0xFFFF) template_chunk = alt->tmpl_cid;
            fprintf(stderr, "V2-LVX-ALT: level %u -> console finale head %04X (view %d rows, script %04X)\n",
                    level, level_chunk, v2_view_h_cur, template_chunk);
        }
    }

    // Load template → shadow animation data (ds:0x2E67)
    // Exact replica of sub_111b1: CMP ax, word_2B351; JZ skip
    if (template_chunk != 0xFFFF && template_chunk != v2gs(shadow).template_chunk()) {
        v2gs(shadow).template_chunk(template_chunk);
        uint32_t sz = v2_read_chunk(template_chunk, v2_vm_shadow_animdata, V2_ANIMDATA_SHADOW_SIZE);
        if (sz > 0) { v2_animdata_shadow_valid = true; }
        v2_gen_tmpl_check(template_chunk, v2_vm_shadow_animdata, sz);
    }

    // Load level chunk → DS at offset 0x25B3 (level header)
    uint32_t lsz = v2_read_chunk(level_chunk, shadow + DS_ANIM_SCROLL_DX, 0x10000 - 0x25B3, shadow);  // ds_ctx (class #22)
    // stage-4 II.c: the stripe is a bulk image write — refresh every
    // evacuated field it covers (this is what unfreezes the header fields).
    v2_gs_evac_mirror_span(shadow, 0x25B3, lsz);
    // UX stage 1 (LVX4): an interlude slot places its three vikings
    // individually — its record's 18 bytes ARE the mode-2 position table
    // sub_11446 hands to sub_11569 (3 × {x, y, anim}); the scene header's
    // +0x07 mode byte (just landed at ds:0x25BA above) is 2. Canonical
    // slots: no entry / no bit -> the table keeps the image's zeros and no
    // canonical head mode (0x10 / 6 / 0) ever reads it.
    if (const V2LvxEntry* lx = v2_lvx_find(level)) {
        if (lx->flags & LVX_TRIO) {
            memcpy(shadow + DS_SCENE_TRIO_TBL, lx->trio, sizeof lx->trio);
            v2_gs_evac_mirror_span(shadow, DS_SCENE_TRIO_TBL, sizeof lx->trio);
        }
    }
}

// sub_11204: load level data chunks (tile graphics, tilemap, etc.)
static void v2_load_level_data(uint8_t* shadow) {
    // Do NOT clear shadow segments — init_shadow_early copied the same garbage
    // as real segments. v2_read_chunk overwrites the decompressed portion.
    // Unused portions stay as garbage, matching real segments.
    uint8_t flags = v2gs(shadow).level_flags_b();
    // Orig sub_11204:
    //   test byte_2AAAF, 2;     jnz loc_11254 (intro type 1, retn)
    //   test byte_2AAAF, 0x20;  jnz loc_112a2 (HUD-only, jmp loc_1121b)
    //   test byte_2AAAF, 0x40;  jnz loc_1127b (intro type 2, retn)
    //   fall through → loc_1121b (tile-based)
    bool tile_based = false;
    if (flags & 2) {
        // loc_11254 (intro type 1) — exact copy:
        //   ax=word_2AAC1, di=0x20C8/0x66A8/0xAC88, sub_10cd8 ×3
        //   ax=0x180, di=0, sub_10cd8; retn
        uint16_t chunk = v2gs(shadow).chunk_cur(); // word_2AAC1
        v2_load_chunk_10cd8(shadow, chunk, 0x20C8);
        v2_load_chunk_10cd8(shadow, chunk, 0x66A8);
        v2_load_chunk_10cd8(shadow, chunk, 0xAC88);
        v2_load_chunk_10cd8(shadow, 0x180, 0);
        v2_chunk_shadow_valid = true;
    } else if (flags & 0x20) {
        // loc_112a2 (HUD-only) — exact copy:
        //   ax=0x211, di=0, sub_10cd8; jmp loc_1121b
        v2_load_chunk_10cd8(shadow, 0x211, 0);
        v2_chunk_shadow_valid = true;
        tile_based = true;
    } else if (flags & 0x40) {
        // loc_1127b (intro type 2) — exact copy:
        //   ax=word_2AAC1, di=0x20C8/0x66A8/0xAC88, sub_10cd8 ×3
        //   ax=0x213, di=0, sub_10cd8; retn
        uint16_t chunk = v2gs(shadow).chunk_cur(); // word_2AAC1
        v2_load_chunk_10cd8(shadow, chunk, 0x20C8);
        v2_load_chunk_10cd8(shadow, chunk, 0x66A8);
        v2_load_chunk_10cd8(shadow, chunk, 0xAC88);
        v2_load_chunk_10cd8(shadow, 0x213, 0);
        v2_chunk_shadow_valid = true;
    } else {
        tile_based = true;
    }
    if (tile_based) {
        // loc_1121b (orig sub_11204): tile-based level — 4 LZSS decompressions.
        // Orig (eip 0x121B..0x1251):
        //   ax=word_2AAC3,   di=0, es=word_2B33F (=ds:0x2E5F tilegfx),    sub_10982
        //   ax=word_2AAC3+1, di=0, es=word_2B341 (=ds:0x2E61 GS masks),   sub_10982
        //   ax=word_2AAC1,   di=0, es=word_2B343 (=ds:0x2E63 tilemap),    sub_10982
        //   word_2B345 = di    (=ds:0x2E65 = decompressed tilemap size after sub_10982)
        //   ax=word_2AAC5,   di=0, es=word_2B33D (=ds:0x2E5D gs_tiledata), JMP sub_10982 (tail)
        // V2: shadow buffers replace real DS segments. v2_read_chunk = sub_10982 (LZSS).
        // (viewport chunk already cleared at v2_load_level_data entry)
        uint16_t tile_chunk = v2gs(shadow).chunk_tile(); // word_2AAC3
        uint16_t main_chunk = v2gs(shadow).chunk_cur(); // word_2AAC1
        uint16_t bg_chunk   = v2gs(shadow).chunk_bg(); // word_2AAC5

        // 1. tile_chunk → tilegfx (ds:0x2E5F shadow)
        v2_read_chunk(tile_chunk, v2_vm_shadow_tilegfx, V2_TILEGFX_SHADOW_SIZE, shadow);
        v2_tilegfx_shadow_valid = true;

        // 2. tile_chunk+1 → GS masks (ds:0x2E61 shadow)
        v2_read_chunk((uint16_t)(tile_chunk + 1), v2_vm_shadow_gs, V2_GS_SHADOW_SIZE, shadow);
        v2_gs_shadow_valid = true;

        // 3. main_chunk → tilemap (ds:0x2E63 shadow); save decompressed size to ds:0x2E65
        uint32_t sz3 = v2_read_chunk(main_chunk, v2_vm_shadow_tilemap, V2_TILEMAP_SHADOW_SIZE, shadow);
        v2_tilemap_shadow_valid = true;
        v2gs(shadow).decomp_di_end((uint16_t)sz3); // word_2B345 = di after decomp

        // 4. bg_chunk → gs_tiledata (ds:0x2E5D shadow) — tail call in orig
        v2_read_chunk(bg_chunk, v2_vm_shadow_gs_tiledata, V2_GS_TILEDATA_SIZE, shadow);
        v2_gs_tiledata_valid = true;

        // #113 interludes: a TILE level with HUD off ([25CF] bit0 = 0) never
        // exists in the canon (every canonical tile level runs the HUD, the
        // HUD-less screens are chunk-based intros that repaint the split
        // band themselves via 10cd8 di=0). The LVX scenes are the first
        // such combination, and the split-screen band (v2_hud_buf) kept
        // showing the PREVIOUS intro chunk's bottom rows — seen live.
        // Black the band; dead branch on canonical data.
        if (!(v2gs(shadow).level_flags_b() & 1)) {
            memset(v2_hud_buf, 0, sizeof(uint8_t) * 320 * 64);
        }
    }
}
void v2_fntest_call_11204(uint8_t* shadow) {
    v2_load_level_data(shadow);
}

// Combined loader for backward compatibility (called from game loop)
[[maybe_unused]] static void v2_load_level(uint8_t* shadow) {
    uint16_t level = v2gs(shadow).level_load();
    if (level == v2_current_level) return;
    v2_load_template(shadow);
    v2_load_level_data(shadow);
}

// Load pristine EXE data segment from ds_static.bin into shadow DS.
// This contains static data only: lookup tables, VGA constants, slope tables, etc.
// NO runtime data (no segments, no PRNG, no DATA.DAT header).
// After this, v2_startup() fills runtime data via sub_12948..sub_108b8.
bool v2_load_exe_ds() {
    FILE* f = fopen("ds_static.bin", "rb");
    if (!f) {
        printf("V2: ERROR: cannot open ds_static.bin\n");
        return false;
    }
    size_t read = fread(v2_vm_shadow_ds, 1, V2_VM_SHADOW_SIZE, f);
    fclose(f);
    if (read != V2_VM_SHADOW_SIZE) {
        printf("V2: ERROR: ds_static.bin: read %zu bytes, expected %d\n", read, V2_VM_SHADOW_SIZE);
        return false;
    }
    v2_vm_acc_base = v2_vm_shadow_ds;
    v2_shadow_initialized = true;
    // Sync race-prone async-modified bytes from real to shadow BEFORE enabling
    // v2_render_callback. Render thread has been DECing real[0xA39C] since
    // program start; shadow had cb_enabled=false → no DECs. To eliminate the
    // accumulated delta, snapshot real's current value into shadow under
    // the render mutex (which render thread takes for its own DEC). After
    // enable, both DEC tick-for-tick atomically.
    if (v2_vm_real_ds_ptr) {
        std::lock_guard<std::mutex> _lk(v2_ds_modify_mutex);
        uint16_t r_a39c = *(uint16_t*)(v2_vm_real_ds_ptr + DS_VSYNC_COUNT);
        uint16_t r_7efe = *(uint16_t*)(v2_vm_real_ds_ptr + DS_PAL_REQ);
        v2gs(v2_vm_shadow_ds).vsync_count(r_a39c);
        v2gs(v2_vm_shadow_ds).pal_req(r_7efe);
        v2_render_cb_enabled.store(true, std::memory_order_release);
        fprintf(stderr, "V2-INIT-SYNC: v2gs(shadow).vsync_count_lobref()=%04X v2gs(shadow).pal_req_lobref()=%04X (from real)\n",
                r_a39c, r_7efe);
    } else {
        v2_render_cb_enabled.store(true, std::memory_order_release);
        fprintf(stderr, "V2-INIT-SYNC: SKIPPED — real_ds_ptr is null\n");
    }
    printf("V2: loaded ds_static.bin (%zu bytes), ds[0x945A]=%04X\n",
           read, *(uint16_t*)(v2_vm_shadow_ds + 0x945A));
    return true;
}
// K1 units (35-43): parameterless DS clear/init leaves of the sub_11080
// level-load chain — full-DS contract, no input registers.
void v2_fntest_call_sub_11192(uint8_t* test_shadow) { v2_clear_bit_flags_11192(test_shadow); }
void v2_fntest_call_sub_111a1(uint8_t* test_shadow) { v2_clear_sprite_table_111a1(test_shadow); }
void v2_fntest_call_sub_111df(uint8_t* test_shadow) { v2_clear_viking_state_111df(test_shadow); }
void v2_fntest_call_sub_137f1(uint8_t* test_shadow) { v2_clear_obj_slots_137f1(test_shadow); }
void v2_fntest_call_sub_12fb3(uint8_t* test_shadow) { v2_clear_sprite_res_12fb3(test_shadow); }
void v2_fntest_call_sub_12ce4(uint8_t* test_shadow) { v2_viking_health_init_12ce4(test_shadow); }
void v2_fntest_call_sub_11446(uint8_t* test_shadow) { v2_game_mode_init_11446(test_shadow); }
void v2_fntest_call_sub_1450b(uint8_t* test_shadow, uint16_t al, uint16_t si, uint16_t di) {
    v2_save_game_1450b(test_shadow, (uint8_t)al, si, di);
}
// K2a units (44-47): level-init leaves with data-directed axes.
void v2_fntest_call_sub_11397(uint8_t* test_shadow) { v2_collision_lut_init_11397(test_shadow); }
void v2_fntest_call_sub_116e3(uint8_t* test_shadow) { v2_level_desc_init_116e3(test_shadow); }
void v2_fntest_call_111b1(uint8_t* shadow) {
    v2_load_template(shadow);
}
void v2_fntest_call_11439(uint8_t* shadow) {
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = shadow;
    bool saved_tv = v2_tilegfx_shadow_valid;
    v2_tilegfx_shadow_valid = true;   // v2 own tilegfx copy (runner-seeded)   // tilegfx resolve -> shared m2c zone (unit-136 channel)
    v2_render_flag_init_11439(shadow);
    v2_tilegfx_shadow_valid = saved_tv;
    v2_vm_acc_base = saved_acc;
}
