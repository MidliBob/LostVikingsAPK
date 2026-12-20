// The lockstep's batch line (src/sdl/net/wire.h).
#include <string>
#include <vector>
#include "unit.h"
#include "net/wire.h"

namespace {
V2NetEvent ev(int frame, uint8_t kind, const char* action) { V2NetEvent e; e.frame = frame; e.kind = kind; e.action = action; return e; }
}

UNIT_TEST(wire_a_batch_as_text) {
    const std::vector<V2NetEvent> evs = { ev(120, 0, "RIGHT"), ev(121, 1, "RIGHT"), ev(121, 2, "p"), ev(130, 0, "SPACE@2") };
    const std::string line = v2_net_encode_batch(1, 77, evs), empty = v2_net_encode_batch(0, 5, {});
    CHECK_STR(line.c_str(), "I 1 77 4 120/KD/RIGHT 121/KU/RIGHT 121/KR/p 130/KD/SPACE@2\n");
    CHECK_STR(empty.c_str(), "I 0 5 0\n");
}

UNIT_TEST(wire_a_batch_read_back) {
    const std::vector<V2NetEvent> evs = { ev(120, 0, "RIGHT"), ev(121, 1, "RIGHT"), ev(121, 2, "p"), ev(130, 0, "SPACE@2") };
    std::string line = v2_net_encode_batch(2, 123456, evs);
    line.pop_back();                                   // the receiver hands a line without its newline
    int player = -1; long read_n = -1; std::vector<V2NetEvent> got;
    CHECK(v2_net_decode_batch(line, player, read_n, got));
    CHECK_EQ(player, 2); CHECK_EQ(read_n, 123456L); CHECK_EQ(got.size(), evs.size());
    for (size_t i = 0; i < got.size() && i < evs.size(); i++) {
        CHECK_EQ(got[i].frame, evs[i].frame); CHECK_EQ(got[i].kind, evs[i].kind); CHECK(got[i].action == evs[i].action);
    }
}

UNIT_TEST(wire_an_empty_batch) {
    int player = -1; long read_n = -1; std::vector<V2NetEvent> got = { ev(1, 0, "x") };
    CHECK(v2_net_decode_batch("I 0 9 0", player, read_n, got));
    CHECK_EQ(player, 0); CHECK_EQ(read_n, 9L); CHECK(got.empty());      // what the vector held is gone
}

UNIT_TEST(wire_what_is_no_batch) {
    int player; long read_n; std::vector<V2NetEvent> got;
    CHECK(!v2_net_decode_batch("I", player, read_n, got));                      // no numbers
    CHECK(!v2_net_decode_batch("I 1", player, read_n, got));
    CHECK(!v2_net_decode_batch("I 1 2", player, read_n, got));                  // no count
    CHECK(!v2_net_decode_batch("I 1 2 2 10/KD/a", player, read_n, got));        // fewer events than counted
    CHECK(!v2_net_decode_batch("I 1 2 1 10/XX/a", player, read_n, got));        // no such kind
    CHECK(!v2_net_decode_batch("I 1 2 1 10 KD a", player, read_n, got));        // not frame/kind/action
    CHECK(!v2_net_decode_batch("I 1 2 1 x/KD/a", player, read_n, got));         // no frame
}
