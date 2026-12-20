// memory.inc — the function tests' wrappers over the replicas of engine/memory.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of memory.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

// fn-test (#62): the delivery unit runs without the barrier channel that
// normally publishes the real-DS segment — expose a setter.
void v2_fntest_set_current_ds(uint16_t v) { v2_current_ds_val = v; }
// Sprite-shadow window for unit 70's dest-content compare (loop writes from
// offset 0; also lets the runner 0xCC-baseline / porch-corrupt the window).
uint8_t* v2_fntest_sprite_shadow_win(uint32_t off) {
    return (off < V2_SPRITE_SHADOW_SIZE) ? v2_sprite_shadow + off : nullptr;
}

void v2_fntest_set_tilemap(const uint8_t* data, uint32_t len) {
    if (len > V2_TILEMAP_SHADOW_SIZE) len = V2_TILEMAP_SHADOW_SIZE;
    memset(v2_vm_shadow_tilemap, 0, V2_TILEMAP_SHADOW_SIZE);
    memcpy(v2_vm_shadow_tilemap, data, len);
}
uint8_t* v2_fntest_tilemap_ptr(void) { return v2_vm_shadow_tilemap; }
void v2_fntest_set_gs_tiledata(const uint8_t* data, uint32_t len) {
    if (len > V2_GS_TILEDATA_SIZE) len = V2_GS_TILEDATA_SIZE;
    memset(v2_vm_shadow_gs_tiledata, 0, V2_GS_TILEDATA_SIZE);
    memcpy(v2_vm_shadow_gs_tiledata, data, len);
}
uint8_t* v2_fntest_fs_ptr(void) { return v2_vm_shadow_fs; }
void v2_fntest_clear_fs(uint8_t fill) { memset(v2_vm_shadow_fs, fill, 0x10000); }
void v2_fntest_set_animdata(const uint8_t* data, uint32_t len) {
    if (len > V2_ANIMDATA_SHADOW_SIZE) len = V2_ANIMDATA_SHADOW_SIZE;
    memset(v2_vm_shadow_animdata, 0, V2_ANIMDATA_SHADOW_SIZE);
    memcpy(v2_vm_shadow_animdata, data, len);
    v2_animdata_shadow_valid = true;
}
uint8_t* v2_fntest_vga_ptr(void) {
    return v2_vga;
}
// Units 102-103: sub_16235 (partner stash) / sub_16243 (partner fetch).
void v2_fntest_call_sub_16235(uint8_t* test_shadow, uint16_t si, uint16_t di) {
    uint16_t addr = (uint16_t)((uint16_t)(di << 4) + v2gs(test_shadow).coll_bit_idx() + 0x1B25);
    *(uint16_t*)(test_shadow + addr) = si;
}
uint16_t v2_fntest_call_sub_16243(uint8_t* test_shadow, uint16_t di) {
    uint16_t addr = (uint16_t)((uint16_t)(di << 4) + v2gs(test_shadow).coll_bit_idx() + 0x1B25);
    return *(uint16_t*)(test_shadow + addr);
}

void v2_fntest_reset_v2_dac(void) { memset(v2_dac_shadow, 0, 768); }
uint8_t* v2_fntest_dac_shadow_ptr(void) { return v2_dac_shadow; }
