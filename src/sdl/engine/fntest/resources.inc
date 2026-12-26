// resources.inc — the function tests' wrappers over the replicas of engine/resources.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of resources.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

// Unit-31 wrappers: run v2_read_chunk against a caller buffer and expose the
// v2 side effects the runner compares (ring = shadow FS window, the ds:0x2BB4
// header mirror). v2_fntest_set_data_file_v2 switches the v2 file handle to a
// synthetic fixture (paired with the oracle-side v2_fntest_set_data_file).
int v2_fntest_set_data_file_v2(const char* path) {
    if (v2_data_handle) { fclose(v2_data_handle); v2_data_handle = nullptr; }
    v2_data_handle = fopen(path, "rb");
    return v2_data_handle ? 1 : 0;
}
// Unit-32: raw-chunk read (sub_10cd8's file half). hdr10_out = 8-byte table
// entry + plane_size; returns plane_size (0 on failure/0xFFFA).
uint32_t v2_fntest_call_raw_chunk(uint16_t chunk_id, uint8_t* dest,
                                             uint8_t* hdr10_out) {
    g_game.fill(DS_CHUNK_HDR, 8, 0);                   // the entry's baseline per case
    uint16_t ps = v2_read_raw_chunk(g_game, chunk_id, dest, 0x40000);
    memcpy(hdr10_out, g_game.ds + DS_CHUNK_HDR, 8);    // the entry as the reader left it in the DS
    st16(hdr10_out + 8, ps);
    return ps;
}
uint32_t v2_fntest_call_read_chunk(uint16_t chunk_id, uint8_t* dest,
                                              uint8_t* ring_out, uint8_t* hdr10_out) {
    memset(v2_vm_shadow_fs, 0, 0x1000);          // deterministic ring baseline per case
    g_game.fill(DS_CHUNK_HDR, 10, 0);            // header mirror baseline
    uint32_t n = v2_read_chunk(g_game, chunk_id, dest, 0x10000);
    memcpy(ring_out, v2_vm_shadow_fs, 0x1000);
    memcpy(hdr10_out, v2_vm_shadow_ds + DS_CHUNK_HDR, 10);
    return n;
}
