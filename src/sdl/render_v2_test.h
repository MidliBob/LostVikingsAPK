// render_v2_test.h — what render_v2_test.cpp gives the other modules: the frame the presenter's render callback
// prepared for the window.
#pragma once
#include <cstdint>
#include "v2_smooth.h"   // V2PresentLayers

void render_callback_v2(void* state);   // called every frame by the presenter: prepares the frame in stableBuffer
extern int v2_present_w;   // the width of the frame in stableBuffer (w is the buffer's stride)
// render_v2_test.cpp: the layers of the frame being presented (nullptr: the flat frame in
// stableBuffer), and whether stableBuffer holds the flat frame beside them (the selftest's reference)
extern const V2PresentLayers* v2_present_layers_cur;
extern bool v2_present_ref_valid;
