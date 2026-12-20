// input.inc — the function tests' wrappers over the replicas of engine/input.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of input.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

// (#84) unit sub_12352: a call wrapper for the fn-test runner (same body the
// INPUT_UPDATE signal runs).
void v2_fntest_call_12352_iter(uint8_t* shadow) {
    v2_read_input_12352_iter(shadow);
}

// sub_12345 mirror: clear the input accumulator pair (ds:0x3B6 / ds:0x3B8).
void v2_fntest_call_clear_12345(uint8_t* test_shadow) {
    v2gs(test_shadow).input_keys(0);
    v2gs(test_shadow).input_edges(0);
}
