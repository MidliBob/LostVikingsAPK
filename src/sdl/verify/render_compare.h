// render_compare.h — what render_compare.cpp gives the other files: the pixel compare of the final page (A2) and the
// palette probe.
#pragma once
#include <cstdint>

// The dirty-lag classification counters of the A2 pixel compare (printed by the headless render-diff summary).
extern uint64_t v2_render_lag_frames, v2_render_lag_px;

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
void v2_verify_render_buf(int frame);
extern uint64_t v2_pal_probe_frames, v2_pal_probe_diverged, v2_pal_probe_colors;
#ifndef V2_ONLY
void v2_palette_probe(uint8_t* s);
#endif
