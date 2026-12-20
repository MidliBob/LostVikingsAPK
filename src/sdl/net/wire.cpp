// wire.cpp — the lockstep's lines as text (net/wire.h): what goes over the socket for a batch of input events, and
// its reading back. No socket and no game state here: text in, text out.
#include <cstdlib>
#include <cstring>
#include "net/wire.h"

std::string v2_net_encode_batch(int player, long read_n, const std::vector<V2NetEvent>& evs) {
    std::string s = "I " + std::to_string(player) + " " + std::to_string(read_n) + " " + std::to_string(evs.size());
    for (const V2NetEvent& e : evs) {
        s += " " + std::to_string(e.frame) + "/" + (e.kind == 0 ? "KD" : e.kind == 1 ? "KU" : "KR") + "/" + e.action;
    }
    s += "\n";
    return s;
}
bool v2_net_decode_batch(const std::string& line, int& player, long& read_n, std::vector<V2NetEvent>& evs) {
    // "I p n c f/k/a f/k/a ..."
    const char* c = line.c_str() + 1;
    char* end = nullptr;
    player = (int)strtol(c, &end, 10); if (end == c) return false; c = end;
    read_n = strtol(c, &end, 10);      if (end == c) return false; c = end;
    long cnt = strtol(c, &end, 10);    if (end == c) return false; c = end;
    evs.clear();
    for (long i = 0; i < cnt; i++) {
        while (*c == ' ') c++;
        if (!*c) return false;
        V2NetEvent e;
        e.frame = (int)strtol(c, &end, 10); if (end == c || *end != '/') return false; c = end + 1;
        if      (!strncmp(c, "KD/", 3)) e.kind = 0;
        else if (!strncmp(c, "KU/", 3)) e.kind = 1;
        else if (!strncmp(c, "KR/", 3)) e.kind = 2;
        else return false;
        c += 3;
        const char* sp = c;
        while (*sp && *sp != ' ') sp++;
        e.action.assign(c, (size_t)(sp - c));
        c = sp;
        evs.push_back(e);
    }
    return true;
}
