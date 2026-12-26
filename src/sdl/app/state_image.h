// state_image.h — what state_image.cpp gives the other files: the state image: a full snapshot of the world (save,
// load, the lockstep's image, rewind).
#pragma once
#include <cstdint>
#include <vector>
#include "v2_gamestate.h"   // GameState

// (direction V step 2) A full state snapshot of the world to / from a file; 0 = done.
int v2_state_save(const char* path);
int v2_state_load(const char* path);

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
bool v2_file_read_all(const char* path, std::vector<uint8_t>& out);
void v2_rw_capture();
bool v2_rw_restore(GameState& g);

// The same for a caller that still holds the DS as a pointer; they go when those callers take a GameState.
inline bool v2_rw_restore(uint8_t* s) { GameState g{s}; return v2_rw_restore(g); }
