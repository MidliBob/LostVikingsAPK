// wire.h — what wire.cpp gives the other files: the lockstep's lines as text. A batch is one player's input events
// for one read of the game: "I <player> <read> <count> <frame>/<KD|KU|KR>/<action> ...\n" (v2_net.h V2NetEvent).
#pragma once
#include <string>
#include <vector>
#include "v2_net.h"

std::string v2_net_encode_batch(int player, long read_n, const std::vector<V2NetEvent>& evs);
// False for a line that is no batch: a number missing, an event that is not frame/kind/action, fewer events than
// the count says. `line` begins with the `I`.
bool v2_net_decode_batch(const std::string& line, int& player, long& read_n, std::vector<V2NetEvent>& evs);
