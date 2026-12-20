// watch.h — of test mode's listener (verify/watch.cpp), what the listener of every build (debug/watch.cpp) calls
// between its own parts. The points themselves are the engine's: engine/watch.h.
#pragma once
#include <cstdint>
#include "engine/watch.h"

// The frame's begin: the judge's fault injection at the entry, the SFX audit's reset before the sequencer's pump,
// the sound parity check after it, the sound slots' symmetry after the special keys' snapshot.
void v2_verify_frame_begin(V2FrameBeginPoint at);

// A level is loaded: the mirror's 0x03BA against the original's (the original leaves the word stale there).
void v2_verify_level_loaded_input(uint8_t* s);
