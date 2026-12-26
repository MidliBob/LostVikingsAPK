// resources.inc — the function tests' wrappers over the replicas of engine/resources.cpp (v2_fn_test.cpp calls them; engine/fntest.h
// declares them). A part of resources.cpp's translation unit in test mode: the file includes this one at its end under
// #ifndef V2_ONLY — the wrappers reach its static replicas, and the game is built without them.

// v2_fntest_set_data_file_v2 switches the v2 file handle to a synthetic fixture (paired with the oracle-side
// v2_fntest_set_data_file).
int v2_fntest_set_data_file_v2(const char* path) {
    if (g_engine.archive) { fclose(g_engine.archive); g_engine.archive = nullptr; }
    g_engine.archive = fopen(path, "rb");
    return g_engine.archive ? 1 : 0;
}
// Units 31 / 32: the readers on the case's world, at the original's addresses.
uint32_t v2_fntest_call_read_chunk_at(uint8_t* world, uint16_t chunk_id, uint16_t es, uint16_t di) {
    GameState w{world};
    return v2_read_chunk(w, chunk_id, es, di);
}
void v2_fntest_call_raw_chunk_at(uint8_t* world, uint16_t chunk_id) {
    GameState w{world};
    v2_read_raw_chunk(w, chunk_id);
}
