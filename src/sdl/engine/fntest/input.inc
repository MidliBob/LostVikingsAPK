// input.inc — the function tests' wrappers over the replicas of engine/input.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of input.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

// Unit sub_12352: a call wrapper for the fn-test runner (same body the
// INPUT_UPDATE signal runs).
void v2_fntest_call_12352_iter(uint8_t* shadow) {
    GameState w{shadow};
    v2_read_input_12352_iter(w);
}

// sub_12345 mirror: clear the input accumulator pair (ds:0x3B6 / ds:0x3B8) — the engine's own function
// (the wrapper used to carry a copy of its two lines, and the unit judged the copy).
void v2_fntest_call_clear_12345(uint8_t* test_shadow) {
    GameState w{test_shadow};
    v2_input_clear_12345(w);
}
