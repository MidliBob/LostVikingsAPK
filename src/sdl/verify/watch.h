// watch.h — of test mode's listener (verify/watch.cpp), what the listener of every build (debug/watch.cpp) calls
// between its own parts. The points themselves are the engine's: engine/watch.h.
#pragma once
#include <cstdint>
#include "engine/watch.h"
#include "v2_gamestate.h"   // GameState

// The frame's begin: the judge's fault injection at the entry, the SFX audit's reset before the sequencer's pump,
// the sound parity check after it, the sound slots' symmetry after the special keys' snapshot.
void v2_verify_frame_begin(V2FrameBeginPoint at);

// A level is loaded: the mirror's 0x03BA against the original's (the original leaves the word stale there).
void v2_verify_level_loaded_input(GameState& g);

// The frame of the original's post-VM records (v2_orig_post_vm_frame, verify/psnap.cpp) for the probes that print it
// beside the mirror's counters; where there is no original — the game — it reads 0, as the variable did there.
#ifndef V2_ONLY
int v2_verify_orig_frame(void);
#else
inline int v2_verify_orig_frame(void) { return 0; }
#endif
