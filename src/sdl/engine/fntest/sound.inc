// sound.inc — the function tests' wrappers over the replicas of engine/sound.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of sound.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

// Unit sub_17749/sub_1774f pair-diff: a call wrapper of the music
// dispatcher mirror.
void v2_fntest_call_music_dispatch(uint8_t* shadow, uint16_t off) {
    GameState w{shadow};
    v2_music_dispatch(w, off);
}
