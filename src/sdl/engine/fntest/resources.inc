// resources.inc — the function tests' wrappers over the replicas of engine/resources.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of resources.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

// v2_fntest_set_data_file_v2 switches the v2 file handle to a synthetic fixture (paired with the oracle-side
// v2_fntest_set_data_file).
int v2_fntest_set_data_file_v2(const char* path) {
    if (v2_data_handle) { fclose(v2_data_handle); v2_data_handle = nullptr; }
    v2_data_handle = fopen(path, "rb");
    return v2_data_handle ? 1 : 0;
}
// Units 31 / 32: the readers on the case's world at the original's addresses. A reader takes its destination as
// an address of v2's memory and the room there: the address of es:di, as a loader passes it.
uint32_t v2_fntest_call_read_chunk_at(uint8_t* world, uint16_t chunk_id, uint16_t es, uint16_t di) {
    GameState w{world};
    uint32_t room = 0;
    uint8_t* dest = v2_far_run(es, di, &room, true, w);
    return v2_read_chunk(w, chunk_id, dest, room);
}
// (sub_10cd8's file half: the plane size goes into ds:2BBCh behind the reader, where v2_load_chunk_10cd8 stores it)
void v2_fntest_call_raw_chunk_at(uint8_t* world, uint16_t chunk_id) {
    GameState w{world};
    uint32_t room = 0;
    uint8_t* dest = v2_far_run(w.seg_chunk(), 0, &room, true, w);
    const uint16_t ps = v2_read_raw_chunk(w, chunk_id, dest, room);
    if (ps) w.decomp_size(ps);
}
