// palette.cpp — the palette: fades, the cycling animations, the UI colours, the DAC writes.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "engine/palette.h"
#include "app/lvx.h"
#include "engine/fntest.h"
#include "engine/loop.h"
#include "engine/video.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_lvx.h"
#include "v2_obj_view.h"
#include "v2_render_funcs.h"

// sub_10fe6: write full palette to VGA DAC. Reads 768 bytes from ds:0x8202 —
// the asm HARDCODES the source (0x0FEC: MOV si, 8202h); word_303E0 is only the
// source pointer of the sub_10ffc partial animation bursts, NOT of this full
// upload. (An earlier comment here claimed [word_303E0] — wrong.)
// Original: OUT 0x3C8=0 (start color), REP OUTSB 0x300 bytes to port 0x3C9, then setPalette().
// For v2: palette in shadow DS at 0x8202, applied by render callback. DS write: word_303DE=0.
void v2_pal_dac_write_10fe6(uint8_t* s) {
    v2gs(s).pal_req(0); // word_303DE = 0 (palette write complete)
    // Original VGA DAC write:
    // OUT(0x3C8, 0);  // start at color 0
    // REP OUTSB ds:0x8202, 0x300 bytes → port 0x3C9
    // for (i=0; i<256; i++) setPalette(i, ds[0x8202+i*3+0]<<2, ds[0x8202+i*3+1]<<2, ds[0x8202+i*3+2]<<2);
    // v2 shadow DAC (task #22): full upload, source hardcoded ds:0x8202.
    memcpy(v2_dac_shadow, s + DS_PAL_OUT, 768);
}

// sub_10ffc: palette animation (underwater/lava cycling). Processes 8 animation slots (bx=7→0).
// Each slot: check enable flag, copy timer, compute color range, write partial palette to VGA DAC.
// DS writes: [bx+0x258C] = timer copy, word_303DE = 0. VGA: OUT + setPalette for affected ranges.
void v2_pal_anim_10ffc(uint8_t* s) {
    v2gs(s).pal_req(0); // word_303DE = 0
    uint16_t pal_base = v2gs(s).pal_src_ptr(); // word_303E0 = palette data pointer
    for (int16_t bx = 7; bx >= 0; bx--) {
        uint8_t mask = s[(uint16_t)(bx - LUT_BYTE_OR)]; // bit mask from table
        if (!(v2gs(s).pal_anim_en_b() & mask)) continue;          // byte_2AA63: animation enable bits
        if (s[bx + DS_PAL_ANIM_TIMER] != 0) continue;          // timer not zero → skip
        v2_objmem_w8(s, (uint16_t)(bx + DS_PAL_ANIM_TIMER),
                     s[bx + DS_PAL_ANIM_RELOAD]);                          // reset timer from reload value
        uint8_t end_color = s[bx + DS_PAL_ANIM_END];
        uint8_t start_color = s[bx + DS_PAL_ANIM_START];
        // Orig 0x1023: MOVZX cx,byte[259C]; SUB cl,[2594] — 8-bit SUB (CH stays 0);
        // JZ next (ZF of the BYTE) / JS loc_1104d (SF = BIT 7 of the byte result).
        // NOT an int16 model: end=0x00,start=0xFF gives diff8=0x01, SF=0 → the
        // POSITIVE path runs with count=2 and DAC index wrapping 0xFF→0x00
        // (unit-34 finding: the old int16 range sent this to the negative path).
        uint8_t diff8 = (uint8_t)(end_color - start_color);
        if (diff8 == 0) continue;
        // Both branches are pure VGA DAC writes (OUT 0x3C8/0x3C9), no DS effects:
        // bit7=0: OUT(0x3C8, start_color); count=diff8+1 (INC cx, ch=0); REP OUTSB
        //         count*3 bytes from ds:[word_303E0 + start_color*3].
        // bit7=1 (loc_1104d): NEG cl → count=(uint8)(start-end)+1; OUT(0x3C8, end);
        //         REP OUTSB count*3 bytes from ds:[word_303E0 + end_color*3]:
        //         `MOV al,[bx+259C]` overwrites AL while AH is still 0 from
        //         `MOV ax,cx` (count <= 255), so AX = end color and
        //         si = ax*3 + [303E0] = the window itself. (An earlier mirror
        //         read this as count*3 — a misread that froze the level-2 lift
        //         arrows on constant colors 4..7 instead of the rotating
        //         75..78 window; #87.)
        // v2 shadow DAC (task #22): mirror both bursts from SHADOW data. Source can
        // be 0x7F02 (word_303E0) — NOT 0x8202 — which is why the old "screen =
        // 0x8202 snapshot" display model diverged (V2-PAL-DIVERGE idx 0x71).
        // DAC slot autoincrement wraps 8-bit; (slot*3+i)%768 is byte-exact for it
        // (768 = 256*3 keeps the 3-phase alignment).
        if (!(diff8 & 0x80)) {
            uint16_t count = (uint16_t)diff8 + 1;
            for (uint16_t i = 0; i < count * 3; i++)
                v2_dac_shadow[(start_color * 3 + i) % 768] =
                    s[(uint16_t)(pal_base + start_color * 3 + i)];
        } else {
            uint16_t count = (uint16_t)(uint8_t)(0 - diff8) + 1;
            for (uint16_t i = 0; i < count * 3; i++)
                v2_dac_shadow[(end_color * 3 + i) % 768] =
                    s[(uint16_t)(pal_base + end_color * 3 + i)];
        }
    }
}

// sub_10fa0: palette fade to black. Blocking render loop bx=0→0x45.
// sub_10f03: palette shading — reads ds:0x7F02 (source palette), writes ds:0x8202 (shaded palette).
// Subtracts shade bytes (ds:0x342-0x347) from each RGB component, clamps to [0, 0x3F].
static void v2_pal_shade_10f03(uint8_t* s) {
    uint8_t r_shade = v2gs(s).pal_shade_r_b() | v2gs(s).pal_shade_r2_b();
    uint8_t g_shade = v2gs(s).pal_shade_g_b() | v2gs(s).pal_shade_g2_b();
    uint8_t b_shade = v2gs(s).pal_shade_b_b() | v2gs(s).pal_shade_b2_b();
    uint8_t* src = s + DS_PAL_SRC;
    uint8_t* dst = s + DS_PAL_OUT;
    for (int i = 0; i < 0x100; i++) {
        int r = src[0] - r_shade; if (r < 0) r = 0; if (r >= 0x40) r = 0x3F; dst[0] = (uint8_t)r;
        int g = src[1] - g_shade; if (g < 0) g = 0; if (g >= 0x40) g = 0x3F; dst[1] = (uint8_t)g;
        int b = src[2] - b_shade; if (b < 0) b = 0; if (b >= 0x40) b = 0x3F; dst[2] = (uint8_t)b;
        src += 3; dst += 3;
    }
    v2_gs_evac_mirror_span(s, DS_PAL_OUT, 768);  // stage-4 bridge: bulk writer
}
void v2_pal_fade_seq_10fa0(uint8_t* s) {
    // Fade to black — bx from 0 up to 0x45, 70 iterations (orig 2141-2155).
    // №51: the orig-side "bx = 0x45" debug override has been REMOVED (note at
    // seg000 eip 0xFA1) — the full fade loop is the original behaviour; v2's
    // single-iteration copy was matching the stale hack (M1 call-parity).
    for (uint16_t bx = 0; bx <= 0x45; bx++) {
        v2gs(s).pal_shade_r_b((uint8_t)bx); // byte_28822
        v2gs(s).pal_shade_g_b((uint8_t)bx); // byte_28823
        v2gs(s).pal_shade_b_b((uint8_t)bx); // byte_28824
        v2_pal_shade_10f03(s);                    // sub_10f03: palette shading → ds:0x8202
        { static int _lr=-1; if(_lr<0) _lr=getenv("V2_LADDER_TRACE")?1:0;
          if(_lr){ fprintf(stderr, "LADDER[f%d] req4-set @site1\n", v2_dbg_pre_vm_iter);} }
        v2gs(s).pal_req(4);       // word_303DE = 4 (request palette write)
        v2gs(s).pal_src_ptr(DS_PAL_OUT);  // word_303E0 = shaded palette pointer
        // Original: CALL sub_16775; CALL sub_10130
        v2_page_flip_16775(s);                     // sub_16775: page flip DS writes
        v2_vsync_wait_10130(s);                     // sub_10130: vsync + palette dispatch (DS: DEC A39C)
    }
    v2gs(s).pal_shade_r_b(0);                                                       // MOV byte_28822, 0
    v2gs(s).pal_shade_g_b(0);                                                       // MOV byte_28823, 0
    v2gs(s).pal_shade_b_b(0);                                                       // MOV byte_28824, 0
    v2gs(s).pal_src_ptr(DS_PAL_OUT);                                  // MOV word_303E0, 8202h
}
void v2_fntest_call_fade(uint8_t* shadow, int fade_in) {
    if (fade_in) v2_pal_fade_in_10f5d(shadow);
    else         v2_pal_fade_seq_10fa0(shadow);
}

// sub_10255 (seg000 eip 0x0255-0x02AC): rotate one 3-byte palette entry from
// cur=[si+0x259C] to end=[si+0x2594] inside the table at ds:dx. The entry at
// cur*3+dx is saved to word_309e4/byte_309e6 (ds:0x8504-0x8506), the block
// between them shifts down 3 bytes (REP MOVSB forward, DF=0, cx = end*3 -
// cur*3 wrapped uint16), the saved entry lands at end*3+dx. The byte loop IS
// the REP MOVSB model: 16-bit pointer wrap included, so orig-UB inputs
// (end < cur → huge wrapped count) replicate exactly too.
static void v2_pal_rotate_fwd_10255(uint8_t* s, uint16_t si, uint16_t dx) {
    uint8_t cur = s[(uint16_t)(si + DS_PAL_ANIM_END)];                  // AL = [si+259Ch]
    uint8_t endi = s[(uint16_t)(si + DS_PAL_ANIM_START)];                 // AL = [si+2594h]
    uint16_t di = (uint16_t)((uint16_t)((uint16_t)cur * 3) + dx); // ax=cur*3; di=ax+dx
    v2gs(s).byte_save_0_b(s[di]);                                         // byte ptr word_309E4   = [di]
    v2gs(s).byte_save_1_b(s[(uint16_t)(di + 1)]);                         // byte ptr word_309E4+1 = [di+1]
    v2gs(s).byte_save_2_b(s[(uint16_t)(di + 2)]);                         // byte_309E6            = [di+2]
    uint16_t cx = (uint16_t)((uint16_t)((uint16_t)endi * 3 + dx) - di); // cx = end*3+dx - di
    uint16_t src = (uint16_t)(di + 3);                         // si = di+3
    while (cx--) { s[di] = s[src]; di++; src++; }              // REP MOVSB (DF=0)
    s[di] = v2gs(s).byte_save_0_b();                                         // [di]   = word_309E4 lo
    s[(uint16_t)(di + 1)] = v2gs(s).byte_save_1_b();                         // [di+1] = word_309E4 hi
    s[(uint16_t)(di + 2)] = v2gs(s).byte_save_2_b();                         // [di+2] = byte_309E6
}

// sub_1020f (seg000 eip 0x020F-0x0254): the inverse rotate — entry at
// cur*3+dx saved (WORD read [di] → word_309e4, byte [di+2] → byte_309e6),
// block shifts up 3 bytes backwards (STD; REP MOVSB with cx = (cur-end)*3
// wrapped, si=di-1, di=di+2), then the saved entry is written at [di-2]
// (WORD) / [di] (byte) where di ended at end*3+dx+2.
static void v2_pal_rotate_back_1020f(uint8_t* s, uint16_t si, uint16_t dx) {
    uint8_t cur = s[(uint16_t)(si + DS_PAL_ANIM_END)];                  // movzx ax, [si+259Ch]
    uint8_t endi = s[(uint16_t)(si + DS_PAL_ANIM_START)];                 // movzx ax, [si+2594h]
    uint16_t di0 = (uint16_t)((uint16_t)((uint16_t)cur * 3) + dx); // di=cur*3+dx
    v2gs(s).byte_save_0_b(s[di0]);                                        // word_309E4 = [di] (WORD, LE)
    v2gs(s).byte_save_1_b(s[(uint16_t)(di0 + 1)]);
    v2gs(s).byte_save_2_b(s[(uint16_t)(di0 + 2)]);                        // byte_309E6 = [di+2]
    uint16_t cx = (uint16_t)((uint16_t)((uint16_t)cur - (uint16_t)endi) * 3); // cx=(cur-end)*3
    uint16_t sp = (uint16_t)(di0 - 1);                         // si = di-1
    uint16_t dp = (uint16_t)(di0 + 2);                         // di = di+2
    while (cx--) { s[dp] = s[sp]; dp--; sp--; }                // STD; REP MOVSB; CLD
    s[(uint16_t)(dp - 2)] = v2gs(s).byte_save_0_b();                         // [di-2] = word_309E4 (WORD, LE)
    s[(uint16_t)(dp - 1)] = v2gs(s).byte_save_1_b();
    s[dp] = v2gs(s).byte_save_2_b();                                         // [di] = byte_309E6
}

// sub_101be (seg000): Palette cycling for UI elements.
// Verified with seg000 lines 2086-2148.
// Iterates 8 palette channels (si=7 down to 0).
// For each: checks mask (byte_2AA63 at ds:0x2583), counter at [si+0x258C].
// If counter reaches 0: rotates 3-byte palette entries (sub_10255 for cur<end:
// block shifts down, saved entry lands at end; sub_1020f for cur>end: the reverse).
// DS writes: DEC [si+0x258C], word_303DE=2, palette buffer rotations at ds:0x8202+ area.
// UX stage 1 tail (2026-09-05): the console's palette-animation timers tick
// once per 3 frames (20 Hz) — 60 fps Mednafen recordings of the attract
// scenes: Prehistoria grass (reload 2) steps every 6 frames in 32256 of 32256
// intervals, Egypt torches (reload 2) every 6, the Factory letter light
// (reload 1) every 3 — while sub_101be decrements them every 70 Hz tick. LVX
// slots flagged LVX_PALTICK3 (the five Genesis scenes) run the decrement on a
// time-true accumulator: +2 per tick, one console tick at 7 (= 3.5 ticks =
// 3 frames at 60 Hz), the same model as the autoscroll layer; non-tick
// frames do nothing, like the console's. Canonical slots carry no flag —
// their behaviour is byte-identical to before. Reset on level load.
static uint8_t v2_pal_tick_acc = 0;
void v2_pal_tick_reset(void) { v2_pal_tick_acc = 0; }
void v2_pal_ui_cycle_101be(uint8_t* s) {
    if (v2_lvx_flags(v2gs(s).level()) & LVX_PALTICK3) {
        v2_pal_tick_acc = (uint8_t)(v2_pal_tick_acc + 2);
        if (v2_pal_tick_acc < 7) return;
        v2_pal_tick_acc = (uint8_t)(v2_pal_tick_acc - 7);
    }
    // V2_LADDER_TRACE=1 (level2 ladder saga): log every pal_anim enable-mask
    // change + every slot rotation with frame numbers. Env-gated.
    static int _lt = -1;
    if (_lt < 0) _lt = getenv("V2_LADDER_TRACE") ? 1 : 0;
    if (_lt) {
        static uint8_t prev_en = 0xFF;
        uint8_t en = v2gs(s).pal_anim_en_b();
        if (en != prev_en) {
            fprintf(stderr, "LADDER[f%d] enable %02X->%02X timers=%02X %02X %02X %02X %02X %02X %02X %02X\n",
                v2_dbg_pre_vm_iter, prev_en, en,
                s[DS_PAL_ANIM_TIMER], s[1+DS_PAL_ANIM_TIMER], s[2+DS_PAL_ANIM_TIMER], s[3+DS_PAL_ANIM_TIMER],
                s[4+DS_PAL_ANIM_TIMER], s[5+DS_PAL_ANIM_TIMER], s[6+DS_PAL_ANIM_TIMER], s[7+DS_PAL_ANIM_TIMER]);
            prev_en = en;
        }
    }
    if (v2gs(s).pal_anim_en_b() == 0)                                     // TEST byte_2AA63, 0FFh; JZ loc_1020b
        return;                                                     // early exit — NO word_303DE write
    for (int16_t si = 7; si >= 0; si--) {                           // si=7; DEC si; JNS
        uint8_t mask = v2gs(s).pal_anim_en_b();                                    // byte_2AA63
        if (!(s[(uint16_t)(si - LUT_BYTE_OR)] & mask)) continue;        // TEST [si-6C44h], al; JZ
        if (s[si + DS_PAL_ANIM_TIMER] == 0) continue;                         // TEST [si+258Ch]; JZ
        v2_objmem_w8(s, (uint16_t)(si + DS_PAL_ANIM_TIMER),
                     (uint8_t)(s[si + DS_PAL_ANIM_TIMER] - 1));                // DEC [si+258Ch]
        if (s[si + DS_PAL_ANIM_TIMER] != 0) continue;                         // JNZ skip
        // Counter reached 0: rotate palette entries
        uint8_t cur_idx = s[si + DS_PAL_ANIM_END];                          // [si+259Ch] = current
        uint8_t end_idx = s[si + DS_PAL_ANIM_START];                          // [si+2594h] = end
        if (_lt) {
            static int _rc[8] = {0};
            if (_rc[si] < 8 || si == 0)
                fprintf(stderr, "LADDER[f%d] slot%d ROT cur=%02X end=%02X en=%02X lut=%02X (#%d)\n",
                    v2_dbg_pre_vm_iter, si, cur_idx, end_idx,
                    v2gs(s).pal_anim_en_b(), s[(uint16_t)(si - LUT_BYTE_OR)], ++_rc[si]);
        }
        // word_309e4 is at linear 0x309E4 = ds:0x8504 (NOT 0x7944).
        if (cur_idx < end_idx) {
            // orig: mov dx,8202h; call sub_10255; mov dx,7F02h; call sub_10255
            v2_pal_rotate_fwd_10255(s, (uint16_t)si, DS_PAL_OUT);
            v2_pal_rotate_fwd_10255(s, (uint16_t)si, DS_PAL_SRC);
        } else {
            // orig: mov dx,8202h; call sub_1020F; mov dx,7F02h; call sub_1020F
            v2_pal_rotate_back_1020f(s, (uint16_t)si, DS_PAL_OUT);
            v2_pal_rotate_back_1020f(s, (uint16_t)si, DS_PAL_SRC);
        }
        // stage-4 bridge: the rotates shuffle both palettes through raw
        // pointers — refresh the members from the image after each slot.
        v2_gs_evac_mirror_span(s, DS_PAL_OUT, 768);
        v2_gs_evac_mirror_span(s, DS_PAL_SRC, 768);
    }
    v2gs(s).pal_req(2);                                  // word_303DE = 2
}

// sub_1C8F1 (seg003): flagged tile rendering — FS side effects only.
// Original: seg003 lines 27-64 (eip 0x00C1..0x0108).
// Iterates viewport tiles (0x2B×0x19), checks fs:[di] for bits 9 and 1.
// If both set: AND fs:[di], ax (caller passes ax=0xFFFE, clears bit 0).
// sub_10e99 (standalone, non-VM): Palette color correction.
// Copies ds:0x7F02 → ds:0x8202 (256×3 bytes = 768 bytes) with color offset adjustment.
// Color offsets: R = ds:0x342 | ds:0x345, G = ds:0x343 | ds:0x346, B = ds:0x344 | ds:0x347.
// First 16 colors: 3 corrected + 45 raw bytes. Remaining 240 colors: 3 corrected each.
// Exact replica of seg000 sub_10e99 (eip 0x0E99..0x0F5C).
void v2_pal_correct_10e99(uint8_t* s) {
    // Exact replica of seg000 sub_10e99 (lines 1961-2034).
    // Color 0: 3 corrected bytes. Colors 1-15: 45 raw bytes. Colors 16-255: 240×3 corrected.
    uint8_t r_off = v2gs(s).pal_shade_r_b() | v2gs(s).pal_shade_r2_b();
    uint8_t g_off = v2gs(s).pal_shade_g_b() | v2gs(s).pal_shade_g2_b();
    uint8_t b_off = v2gs(s).pal_shade_b_b() | v2gs(s).pal_shade_b2_b();

    uint8_t* source = s + DS_PAL_SRC;
    uint8_t* destination = s + DS_PAL_OUT;

    // Color 0: corrected. Exact 8086 model (unit 56, div #23): SUB al,off is
    // 8-BIT; JNS clamps on the sign of the WRAPPED result (bit 7), then
    // TEST al,0x40 saturates on bit 6 — NOT a true-difference clamp (differs
    // when source/offset exceed 0x3F; live DAC data never does).
    {
        uint8_t d = (uint8_t)(source[0] - r_off);
        if (d & 0x80) d = 0;
        if (d & 0x40) d = 0x3F;
        destination[0] = d;
        d = (uint8_t)(source[1] - g_off);
        if (d & 0x80) d = 0;
        if (d & 0x40) d = 0x3F;
        destination[1] = d;
        d = (uint8_t)(source[2] - b_off);
        if (d & 0x80) d = 0;
        if (d & 0x40) d = 0x3F;
        destination[2] = d;
    }
    // Colors 1-15: 45 raw bytes (CMP cx, 0xF1 → MOV cx, 0x2D → LODSB/STOSB loop)
    memcpy(destination + 3, source + 3, 0x2D);
    source += 3 + 0x2D;
    destination += 3 + 0x2D;

    // Colors 16-254: 239 corrected (MOV cx, 0xF0 → LOOP: DEC cx first, 239 iterations)
    // Color 255 is NOT processed in original (LOOP exits at cx=0 before body runs).
    for (int i = 0; i < 239; i++) {
        uint8_t d = (uint8_t)(source[0] - r_off);   // 8-bit SUB + JNS/TEST 0x40 (see color 0)
        if (d & 0x80) d = 0;
        if (d & 0x40) d = 0x3F;
        destination[0] = d;

        d = (uint8_t)(source[1] - g_off);
        if (d & 0x80) d = 0;
        if (d & 0x40) d = 0x3F;
        destination[1] = d;

        d = (uint8_t)(source[2] - b_off);
        if (d & 0x80) d = 0;
        if (d & 0x40) d = 0x3F;
        destination[2] = d;

        source += 3;
        destination += 3;
    }
    // OUT(0x3C8, 0); OUT(0x3C9, palette[0..767]); — VGA palette write, commented for v2
    v2_gs_evac_mirror_span(s, DS_PAL_OUT, 768);  // stage-4: bulk writer → refresh pal_out members
}

// sub_10f5d (eips 0xF5D..0xF9F): palette fade-in — bx from 0x46 down to 0
// (71 steps): shade bytes [342/343/344] = bl -> sub_10F03 -> PAL_REQ=4 +
// SRC_PTR=0x8202 -> sub_16775 -> sub_10130 (the vsync DECs 0xA39C AND
// dispatches the palette write). After the loop: shade = 0 and [303E0] =
// 0x7F02 (normal palette mode). №51: the full 71-iteration loop is the orig
// behaviour — the seg000-side "bx = 0" debug override has been removed.
void v2_pal_fade_in_10f5d(uint8_t* s) {
    for (int16_t bx = 0x46; bx >= 0; bx--) {
        v2gs(s).pal_shade_r_b((uint8_t)bx);
        v2gs(s).pal_shade_g_b((uint8_t)bx);
        v2gs(s).pal_shade_b_b((uint8_t)bx);
        v2_pal_shade_10f03(s);                       // sub_10F03: shade -> ds:0x8202
        { static int _lr=-1; if(_lr<0) _lr=getenv("V2_LADDER_TRACE")?1:0;
          if(_lr){ fprintf(stderr, "LADDER[f%d] req4-set @site3\n", v2_dbg_pre_vm_iter);} }
        v2gs(s).pal_req(4);            // word_303DE = 4 (request)
        v2gs(s).pal_src_ptr(DS_PAL_OUT); // word_303E0 = 0x8202
        v2_page_flip_16775(s);
        v2_vsync_wait_10130(s);
    }
    v2gs(s).pal_shade_r_b(0);
    v2gs(s).pal_shade_g_b(0);
    v2gs(s).pal_shade_b_b(0);
    v2gs(s).pal_src_ptr(DS_PAL_SRC);   // word_303E0 = 0x7F02 (normal)
}
void v2_fntest_call_sub_101be(uint8_t* test_shadow) {
    v2_pal_ui_cycle_101be(test_shadow);
}
void v2_fntest_call_sub_10255(uint8_t* test_shadow, uint16_t si, uint16_t dx) {
    v2_pal_rotate_fwd_10255(test_shadow, si, dx);
}
void v2_fntest_call_sub_1020f(uint8_t* test_shadow, uint16_t si, uint16_t dx) {
    v2_pal_rotate_back_1020f(test_shadow, si, dx);
}
void v2_fntest_call_sub_10e99(uint8_t* test_shadow) { v2_pal_correct_10e99(test_shadow); }
// Units 33-34 (DAC): run the v2 palette-dispatch mirrors on a case image and
// expose the resulting shadow-DAC state. which: 0=sub_10fe6, 1=sub_10ffc.
// The caller resets v2_dac_shadow to the same baseline as the oracle's
// drawPalette before each case (both start equal; only call effects differ).
void v2_fntest_call_pal(uint8_t* test_shadow, int which, uint8_t* dac_out768) {
    if (which == 0) v2_pal_dac_write_10fe6(test_shadow);
    else            v2_pal_anim_10ffc(test_shadow);
    memcpy(dac_out768, v2_dac_shadow, 768);
}
