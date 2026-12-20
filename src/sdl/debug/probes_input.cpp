// probes_input.cpp — the probe taken out of the input read (engine/input.cpp): V2_INPUT_LOG=1, the words every read
// of the game build produced and what fed them. Env-gated, silent otherwise.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "debug/probes.h"
#include "app/log.h"
#include "debug/vars.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/words.h"
#include "render.h"            // input_keys
#include "v2_ds_layout.h"
#include "v2_gamestate.h"

// The mirror of sub_12352 in the game build: the words of this read are stored.
void v2_probe_input_read(uint8_t* shadow, uint16_t ax, uint16_t prev, uint16_t new_kd) {
    // V2_INPUT_LOG=1: every read of this mirror — the game frame, the words it
    // produced (held / edges / the previous word), what fed them (the tap
    // accumulator, the render thread's held word, the ISR word 0x86DE) and the
    // active viking's world position at the read (the previous tick's result)
    { static const bool lg = dbg::is_one("V2_INPUT_LOG");
      if (lg) { const uint16_t vk = v2gs(shadow).active_viking();
          v2_log(Log::Probe, "INPUT f%d keys=%04X edges=%04X prev=%04X | new_kd=%04X held=%04X accum=%04X | vik %02X at %d,%d\n",
                  v2_dbg_pre_vm_iter, ax, (uint16_t)((ax ^ prev) & ax), prev, new_kd, (uint16_t)input_keys, v2gs(shadow).input_accum(),
                  vk, ld16s(shadow + vk + OBJ_WORLD_X), ld16s(shadow + vk + OBJ_WORLD_Y)); } }
}
