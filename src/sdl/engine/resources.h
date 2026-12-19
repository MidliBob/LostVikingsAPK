// resources.h — what resources.cpp gives the other files: the archive: DATA.DAT chunks and the LZSS decompressor.
#pragma once
#include <cstdint>
#include <cstdio>

// A DATA.DAT chunk read without the loader's DS / FS effects on the game: the MT-32 world (v2_mt32.cpp) reads its
// driver, bank, SFX set and tracks so.
uint32_t v2_chunk_read_private(uint16_t cid, uint8_t* dest, uint32_t max_size);

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
extern FILE * v2_data_handle;
uint32_t v2_lzss_decompress(const uint8_t* src, uint8_t* dest, uint16_t decompressed_size, uint8_t* ring_out = nullptr);
uint32_t v2_read_chunk(uint16_t chunk_id, uint8_t* dest, uint32_t max_size, uint8_t* ds_ctx = nullptr);
FILE* v2_open_data_dat(void);
uint16_t v2_read_raw_chunk(uint16_t chunk_id, uint8_t* dest, uint32_t max_size, uint8_t* hdr8_out = nullptr);
