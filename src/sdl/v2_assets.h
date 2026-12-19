// v2_assets.h — what v2_assets.cpp gives the other modules: the stage 5.2 open-asset reader (a directory of
// compiled records in place of DATA.DAT's chunks).
#pragma once
#include <cstdint>

// The store's directory: the console content pack found by v2_main.cpp when V2_ASSETS_DIR is unset (the variable
// keeps precedence). Called before the first chunk read.
extern "C" void v2_assets_set_dir(const char* dir);
extern "C" int v2_assets_on();
// The compiled record of a chunk: returns the payload length, fills the 8-byte table header and the u16 size
// field; the payload is clamped to max_size. 0 on any miss (the caller falls back to DATA.DAT).
extern "C" uint32_t v2_assets_read(uint16_t chunk_id, uint8_t* hdr8, uint16_t* dsize, uint8_t* payload, uint32_t max_size);
