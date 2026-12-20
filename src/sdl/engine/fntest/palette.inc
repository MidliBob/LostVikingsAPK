// palette.inc — the function tests' wrappers over the replicas of engine/palette.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of palette.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

void v2_fntest_call_fade(uint8_t* shadow, int fade_in) {
    if (fade_in) v2_pal_fade_in_10f5d(shadow);
    else         v2_pal_fade_seq_10fa0(shadow);
}

void v2_fntest_call_sub_101be(uint8_t* test_shadow) {
    v2_pal_ui_cycle_101be(test_shadow);
}
void v2_fntest_call_sub_10255(uint8_t* test_shadow, uint16_t si, uint16_t dx) {
    v2_pal_rotate_fwd_10255(test_shadow, si, dx);
}
void v2_fntest_call_sub_1020f(uint8_t* test_shadow, uint16_t si, uint16_t dx) {
    v2_pal_rotate_back_1020f(test_shadow, si, dx);
}
void v2_fntest_call_sub_10e99(uint8_t* test_shadow) { v2_pal_correct_10e99(test_shadow); }
// Units 33-34 (DAC): run the v2 palette-dispatch mirrors on a case image and
// expose the resulting shadow-DAC state. which: 0=sub_10fe6, 1=sub_10ffc.
// The caller resets v2_dac_shadow to the same baseline as the oracle's
// drawPalette before each case (both start equal; only call effects differ).
void v2_fntest_call_pal(uint8_t* test_shadow, int which, uint8_t* dac_out768) {
    if (which == 0) v2_pal_dac_write_10fe6(test_shadow);
    else            v2_pal_anim_10ffc(test_shadow);
    memcpy(dac_out768, v2_dac_shadow, 768);
}
