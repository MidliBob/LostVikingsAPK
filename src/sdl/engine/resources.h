// resources.h — what resources.cpp gives the other files: the archive: DATA.DAT chunks and the LZSS decompressor.
#pragma once
#include <cstdint>
#include <cstdio>
#include "v2_gamestate.h"   // GameState
#include "v2_gamestate.h"   // GameState

// A DATA.DAT chunk read without the loader's DS / FS effects on the game: the MT-32 world (v2_mt32.cpp) reads its
// driver, bank, SFX set and tracks so.
uint32_t v2_chunk_read_private(uint16_t cid, uint8_t* dest, uint32_t max_size);

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
extern FILE * v2_data_handle;
uint32_t v2_lzss_decompress(const uint8_t* src, uint8_t* dest, uint16_t decompressed_size, uint8_t* ring_out = nullptr);
// sub_10982: a chunk of the archive, decompressed into `dest`. `g` is the state the load belongs to: the chunk's
// table entry and its size word, which the original reads straight into the DS (ds:2BB4h, ds:2BBCh), go into it.
// The size decompressed, or 0.
// (ds_off: the destination's offset in the DS when the caller stores the payload there — v2_read_chunk_ds — for
// the chunk trace's line; -1 for a destination that is a buffer of its own)
uint32_t v2_read_chunk(GameState& g, uint16_t chunk_id, uint8_t* dest, uint32_t max_size, int32_t ds_off = -1);
// The same with the DS itself as the destination — the original's es = ds, di = dest_off: the chunk lands in the
// state's image from dest_off on, and the members under it follow.
uint32_t v2_read_chunk_ds(GameState& g, uint16_t chunk_id, uint16_t dest_off);
FILE* v2_open_data_dat(void);
// sub_10cd8's file half: a raw chunk (no LZSS) into `dest`; its table entry goes into the state's DS (ds:2BB4h),
// where the original reads it. The plane size, or 0.
uint16_t v2_read_raw_chunk(GameState& g, uint16_t chunk_id, uint8_t* dest, uint32_t max_size);
