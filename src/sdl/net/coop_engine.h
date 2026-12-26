// coop_engine.h — what coop_engine.cpp gives the other files: the engine's side of co-op: per-player input, the
// active vikings, the logical cameras.
#pragma once
#include <cstdint>
#include <vector>
#include "v2_gamestate.h"   // GameState

extern uint16_t g_coop_sync_level;
void v2_coop_state_write(std::vector<uint8_t>& o);
bool v2_coop_state_read(const uint8_t* p, size_t n, bool restore_frame);
#ifdef V2_ONLY
void v2_viking_select(GameState& g);
#endif
