// probes_camera.cpp — the probes taken out of the camera and scroll functions (engine/camera.cpp): the LVX trace of
// the scroll limits (V2_LVX_TRACE), the level's FS build of sub_173c7, and the four scroll movers' marks of the
// shadow-VGA parity runs (V2_VGAPARITY, the first 200 each).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "debug/probes.h"
#include "app/log.h"
#include "app/lvx.h"
#include "debug/vars.h"
#include "engine/camera.h"     // v2_view_w
#include "engine/loop.h"
#include "engine/memory.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_lvx.h"
#include "v2_render_funcs.h"

// sub_113b0: the scroll limits are set (and pinned on a camera-locked LVX slot).
void v2_probe_lvx_scroll_limits(uint8_t* s, uint16_t fl, const V2LvxEntry* lx, uint16_t width, uint16_t height) {
    if (dbg::is_set("V2_LVX_TRACE"))
        v2_log(Log::Probe, "LVX-TRACE scroll_limits: level=%u (level_load=%u) flags=%04X pin %u,%u map %ux%u view %d -> limits %u,%u\n",
                v2gs(s).level(), v2gs(s).level_load(), fl, lx ? lx->pin_x : 0, lx ? lx->pin_y : 0,
                width, height, v2_view_w, v2gs(s).scroll_limit_x(), v2gs(s).scroll_limit_y());
}

// sub_173c7 on a tile level: the map width is read.
void v2_probe_173c7_dims(uint8_t* s, uint16_t cols) {
    v2_log_out(Log::Probe, "V2-173C7: cols=%d rows=%d bp=%d flag=%02X\n", cols, v2gs(s).map_height(), cols*4, v2gs(s).level_flags_b());
}

// sub_173c7: the GS words are about to be copied behind the tile map.
void v2_probe_173c7_gscopy(uint16_t di_dest) {
    v2_log(Log::Probe, "V2-173C7-GSCOPY: di_dest=%04X (0x78 words → %04X..%04X)\n",
            di_dest, di_dest, di_dest + 0x78*2);
}

// sub_16661: the scroll tracker is about to call its mover (the mark names the mover's address).
void v2_probe_scroll_mark_left(void) {
    static const bool on = dbg::is_set("V2_VGAPARITY");
    if (on) { static int _c=0; if(_c<200){_c++; v2_log(Log::Probe, "V16E75 f%d\n", v2_dbg_pre_vm_iter);} }
}

// sub_16661: the scroll tracker is about to call its mover (the mark names the mover's address).
void v2_probe_scroll_mark_right(void) {
    static const bool on = dbg::is_set("V2_VGAPARITY");
    if (on) { static int _c=0; if(_c<200){_c++; v2_log(Log::Probe, "V16F5F f%d\n", v2_dbg_pre_vm_iter);} }
}

// sub_16661: the scroll tracker is about to call its mover (the mark names the mover's address).
void v2_probe_scroll_mark_top(void) {
    static const bool on = dbg::is_set("V2_VGAPARITY");
    if (on) { static int _c=0; if(_c<200){_c++; v2_log(Log::Probe, "V17049 f%d\n", v2_dbg_pre_vm_iter);} }
}

// sub_16661: the scroll tracker is about to call its mover (the mark names the mover's address).
void v2_probe_scroll_mark_bottom(void) {
    static const bool on = dbg::is_set("V2_VGAPARITY");
    if (on) { static int _c=0; if(_c<200){_c++; v2_log(Log::Probe, "V170B9 f%d\n", v2_dbg_pre_vm_iter);} }
}
