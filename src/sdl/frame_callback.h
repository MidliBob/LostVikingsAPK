// frame_callback.h — what frame_callback.cpp gives the other modules: the frame the presenter's render callback
// prepared for the window.
#pragma once
#include <cstdint>
#include "compose.h"   // V2PresentLayers

void render_callback_v2(void* state);   // called every frame by the presenter: prepares the frame in stableBuffer
extern int v2_present_w;   // the width of the frame in stableBuffer (w is the buffer's stride)
// frame_callback.cpp: the layers of the frame being presented (nullptr: the flat frame in
// stableBuffer), and whether stableBuffer holds the flat frame beside them (the selftest's reference)
extern const V2PresentLayers* v2_present_layers_cur;
extern bool v2_present_ref_valid;
