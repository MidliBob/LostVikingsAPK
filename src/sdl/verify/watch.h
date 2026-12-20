// watch.h — of test mode's listener (verify/watch.cpp), what the listener of every build (debug/watch.cpp) calls
// between its own parts. The points themselves are the engine's: engine/watch.h.
#pragma once
#include <cstdint>

// A level is loaded: the mirror's 0x03BA against the original's (the original leaves the word stale there).
void v2_verify_level_loaded_input(uint8_t* s);
