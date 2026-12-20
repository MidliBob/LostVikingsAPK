// probes_hud.cpp — the probes taken out of the HUD's and the active viking's functions (engine/hud.cpp): the
// blink gate of sub_10813 (#88 forensics and the earlier one-off traces). Closed investigations' instruments: the
// env-gated ones are silent otherwise, the counted ones print their first few lines in every run, as they did.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "debug/probes.h"
#include "app/log.h"
#include "debug/vars.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/words.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_obj_view.h"

// sub_10813 at its entry: the flag byte_2AA9A and the active viking are read.
void v2_probe_blink_entry(uint8_t* shadow, uint8_t flag_9a, uint16_t active) {
    // #88 forensics (V2_10813_LOG=1): entry state of the SHADOW blink gate —
    // pairs with ORIG-10813 in seg000 to find where the verdicts split.
    {
        static const bool _bl = dbg::is_set("V2_10813_LOG");
        if (_bl) {
            // v2_dbg_pre_vm_iter: engine/loop.h
            v2_log(Log::Probe, "V2-10813[f%d]: flag=%02X act=%04X vx=%04X wx=%04X wy=%04X 3B6=%04X 3B8=%04X\n",
                    v2_dbg_pre_vm_iter, flag_9a, active,
                    ld16u(shadow + (uint16_t)(active + OBJ_WORLD_X)),
                    v2gs(shadow).viewport_x(), v2gs(shadow).viewport_y(),
                    v2gs(shadow).input_keys(), v2gs(shadow).input_edges());
        }
    }
}

// sub_10813 past its flag gate.
void v2_probe_blink_pre(uint8_t* shadow, uint8_t flag_9a, uint16_t active, uint16_t prev) {
    { uint16_t _lv = v2gs(shadow).level(); static int _dm2=0;
      if (_lv == 0x002B && _dm2 < 10) { _dm2++;
      v2_log(Log::Probe, "V2-PRE-BLINK[%d]: lv=%04X 117D=%04X 117F=%04X flag=%02X act=%d prev=%d blink=%04X\n",
        _dm2, _lv, v2gs(shadow).render_117d(), v2gs(shadow).render_117f(),
        flag_9a, active, prev, v2gs(shadow).blink_counter()); } }
}

// sub_10813: the active viking is on screen.
void v2_probe_blink_on_screen(uint8_t* shadow, uint8_t flag_9a, uint16_t active, uint16_t prev) {
    { static int _dbg = 0; if (_dbg < 5) { _dbg++;
      uint16_t s_val = ObjMem{shadow, 0}.u16(OBJ_SUB_SLOT);
      uint16_t r_val = v2_vm_real_ds_ptr ? ld16u(v2_vm_real_ds_ptr + OBJ_SUB_SLOT) : 0xDEAD;
      v2_log_out(Log::Probe, "V2-DBG-10813: active=%d prev=%d flag=%02X 414D=%02X s[1A85]=%04X r[1A85]=%04X\n",
        active, prev, flag_9a, shadow[DS_PROBE_414D] /* diag probe INSIDE level_pal_chunks (color #x of pal slot) — raw by intent */, s_val, r_val); } }
}

// sub_10813: the blink hides the active viking's sub-sprite — the mode word it is about to write.
void v2_probe_blink_hide(uint8_t* shadow, uint16_t sub_di) {
    { uint16_t _ta = (uint16_t)(sub_di + OBJ_DIRTY_MODE);
      if (_ta >= 0x117D && _ta <= 0x1181) { static int _bh=0; if(_bh<5){_bh++;
        v2_log(Log::Probe,"V2-BLINK-HIDE: sub_di=%04X addr=%04X was=%04X\n",sub_di,_ta,ld16u(shadow+_ta));} } }
}

// sub_10813: the blink shows the sub-sprite again.
void v2_probe_blink_show(uint8_t* shadow, uint16_t sub_di) {
    { uint16_t _ta = (uint16_t)(sub_di + OBJ_DIRTY_MODE);
      if (_ta >= 0x117D && _ta <= 0x1181) { static int _bs=0; if(_bs<5){_bs++;
        v2_log(Log::Probe,"V2-BLINK-SHOW: sub_di=%04X addr=%04X was=%04X\n",sub_di,_ta,ld16u(shadow+_ta));} } }
}
