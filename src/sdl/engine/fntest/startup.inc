// startup.inc — the function tests' wrappers over the replicas of engine/startup.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of startup.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

void v2_fntest_call_sub_12ca3(uint8_t* test_shadow) { GameState w{test_shadow}; v2_game_state_init_12ca3(w); }
void v2_fntest_call_sub_108b8(uint8_t* test_shadow) { GameState w{test_shadow}; v2_start_level_set_108b8(w); }
