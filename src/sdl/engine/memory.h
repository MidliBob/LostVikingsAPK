// memory.h — what memory.cpp gives the other files: the engine's memory: the shadow DS and the level's segments, the
// segment resolver, the replay of the original's DOS allocations.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState

// Shadow of DS segment (animation table + globals): the full 64KB DS segment.
constexpr uint32_t V2_VM_SHADOW_SIZE = 0x10000;

// V2 VM shadow DS — 64KB copy of DS segment, written by v2 VM opcodes.
// Used by v2 renderer when V2_RENDER_FROM_SHADOW is defined.
// Test mode's: the image of the game's state, which the verification compares with the original's DS. The game
// build has no image — its state is the fields (g_game, v2_gamestate.h).
#ifndef V2_ONLY
uint8_t* v2_vm_get_shadow_ds();
#endif

// Real DS pointer (nullptr in V2_ONLY / before first frame) — gate for
// real-vs-shadow diagnostic compares.
uint8_t* v2_vm_get_real_ds();

// Sync shadow DS from real DS before rendering. Call right before v2_draw_tiles.
void v2_vm_sync_for_render();

// V2 VM shadow tile map — 64KB copy of tile map segment, written by v2 VM.
uint8_t* v2_vm_get_shadow_tilemap();
bool v2_vm_is_tilemap_shadow_valid();

// V2 VM shadow tile graphics — 64KB copy of tile graphics segment.
uint8_t* v2_vm_get_shadow_tilegfx();
bool v2_vm_is_tilegfx_shadow_valid();

// V2 VM shadow animation data (ds:0x2E67)
uint8_t* v2_vm_get_shadow_animdata();
bool v2_vm_is_animdata_shadow_valid();
// V2 VM shadow GS segment (ds:0x2E61, tile masks)
uint8_t* v2_vm_get_shadow_gs();
bool v2_vm_is_gs_shadow_valid();
// V2 VM shadow sound data (ds:0x2E6B)
uint8_t* v2_vm_get_shadow_sound();
bool v2_vm_is_sound_shadow_valid();
// V2 VM shadow chunk buffer (ds:0x2E77)
uint8_t* v2_vm_get_shadow_chunk();
bool v2_vm_is_chunk_shadow_valid();
// V2 VM shadow sprite data — 256KB buffer for decompressed sprites.
// Returns pointer to shadow sprite data if the address falls in shadow range, else nullptr.
uint8_t* v2_vm_get_shadow_sprite(uint32_t linear_addr);
// V2 VM shadow GS tile data segment (ds:0x2E5D): the per-tile lookup data sub_173c7 builds FS from
uint8_t* v2_vm_get_shadow_gs_tiledata();
// Shadow FS segment — the render tilemap (ds:0x2E69), built from ES (tilemap) + GS (tile masks) by sub_173c7
constexpr uint32_t V2_FS_SHADOW_SIZE = 0x10000;
extern uint8_t v2_vm_shadow_fs[V2_FS_SHADOW_SIZE];

// Segment resolver: maps segment value to shadow buffer pointer.
// For standalone v2: fake segments → shadow buffers.
// For verify mode: real segments → real memory via v2_m2c_base.
// The segment words are read from the state g: the game's own unless another is named (a unit's case).
uint8_t* v2_resolve_segment(uint16_t seg, const GameState& g = g_game);

// Called from asm.cpp's INT 21h/48h handler after each successful DosMemAlloc: the returned segment and the 16-byte
// MCB header DOS wrote before it (replayed into the shadow buffers, so the comparisons see no MCB diffs).
void v2_record_alloc(uint16_t seg, const uint8_t* mcb_ptr);

// The game's memory as the 8086 addresses it. A far address is a segment and a 16-bit offset: the offset wraps at
// 64K, and the byte it names lies wherever the original's memory has it — inside the allocation the segment belongs
// to, or, past that allocation's end, in what DOS laid behind it: the 16-byte control block of the next allocation,
// then that allocation's own bytes, and so on. v2 keeps every allocation in a buffer of its own (the shadows of this
// file), so such an address is found by walking them in the order the original allocates them (memory.cpp has the
// list). The allocation a segment belongs to is the one it is the segment of — the word in the DS — and, for a
// segment that is none's, the one whose paragraphs it lies in (a normalized pointer); the original's allocations do
// not overlap, so the two never disagree there. v2_resolve_segment + offset is the same byte as long as the offset
// stays inside the segment's allocation;
// these are for the readers and writers whose offset may leave it — a stream that starts at [si-1] with si = 0
// starts at offset FFFFh.
//   v2_far_run    where the byte at seg:off is, and how many bytes from there (one or more) lie in the same buffer
//                 before the offset wraps — the step of a byte cursor (V2FarCursor). write: the caller stores there.
//                 An address outside everything v2 models gives a byte that reads 0 and keeps no store, and is
//                 reported.
//   v2_far_get    the byte at seg:off.
//   v2_far_get16  the word at seg:off as the original's side reads it: the byte there and the next byte of memory —
//                 at offset FFFFh that is the first byte past the 64K, not offset 0 (src/runtime/asm_16.h raddr_
//                 gives one address, the word is read through it).
//   v2_far_read   n bytes from seg:off, each at (uint16_t)(off + i): in place when they lie in one buffer and do
//                 not wrap, else gathered into scratch (n bytes); returns where they are.
uint8_t* v2_far_run(uint16_t seg, uint16_t off, uint32_t* run, bool write = false, const GameState& g = g_game);
uint8_t v2_far_get(uint16_t seg, uint16_t off, const GameState& g = g_game);
uint16_t v2_far_get16(uint16_t seg, uint16_t off, const GameState& g = g_game);
const uint8_t* v2_far_read(uint16_t seg, uint16_t off, uint32_t n, uint8_t* scratch, const GameState& g = g_game);
// A byte cursor over that memory — the original's LODSB / STOSB with si / di: the byte at seg:off, then the offset
// one further, wrapping at 64K. Reads and stores go to the buffers themselves, in the order they are made: a read
// behind a store into the same bytes sees it, as the original's does.
struct V2FarCursor {
    uint16_t seg, off;
    bool write;
    const GameState& g;
    uint8_t* at = nullptr;
    uint32_t run = 0;
    V2FarCursor(uint16_t seg_, uint16_t off_, bool write_, const GameState& g_ = g_game)
        : seg(seg_), off(off_), write(write_), g(g_) {}
    uint8_t* step() {
        if (!run) at = v2_far_run(seg, off, &run, write, g);
        run--; off++;
        return at++;
    }
    uint8_t get() { return *step(); }
    void put(uint8_t v) { *step() = v; }
};
// The segments v2 keeps longer than the original's allocations. The original's levels fit their blocks; the console
// pack's do not: its tile graphics run to FF00h bytes (the block is 8B80h), a tile map to 36B0h (3130h), a scene's
// sprite banks to 7FF7h (7000h) — and a packed record's stream, which is all literals, may be longer than what the
// FS block has behind FS:1000h (the archive's streams fit: the original refuses B080h bytes and more, loc_1098E).
// v2's buffers hold them: a load that ends behind such a block's own bytes, inside v2's buffer of it, makes the
// block that long — up to that offset a far address of the segment is the buffer's byte, behind it the original's
// neighbours (the next allocation's control block and so on), as it is from the block's own end when the load
// fits. With the original's data every address is the original's.
//   v2_sprite_loaded_end    the sprite segment: the offset behind the last byte of the level's sprite banks
//                           (sub_1167A fills the segment from 0)
//   v2_tilegfx_loaded_end   the tile graphics segment: behind the level's tile set (sub_11204, 1225h)
//   v2_tilemap_loaded_end   the tile map segment: behind the level's map (1240h)
//   v2_fs_stream_end        the FS segment: behind a packed record's stream while the record is decompressed;
//                           0 outside such a load — the stream is the load's own
// The first three travel with the state image. A loader sets its segment's offset to 0 before it loads; the chunk
// reader raises it for the bytes it is about to store (v2_far_loading).
extern uint32_t v2_sprite_loaded_end, v2_tilegfx_loaded_end, v2_tilemap_loaded_end, v2_fs_stream_end;
// n bytes are about to be stored from seg:off on — the first 10000h - off of them before the offset wraps: when
// the address lies in one of those four segments, its offset above is raised to the end of that store.
void v2_far_loading(uint16_t seg, uint16_t off, uint32_t n, const GameState& g = g_game);

// Shadow tile map — copy of the tile map segment (ES = ds:0x2E63).
// Copied from real tile map at frame start. v2 writes go here, not to real memory.
// v2_draw_tiles reads from here when V2_RENDER_FROM_SHADOW is enabled.
static const uint32_t V2_TILEMAP_SHADOW_SIZE = 0x10000; // 64KB max segment
// Shadow tile graphics — copy of the tile graphics segment (ds:0x2E5F).
// Read-only level data, but shadowed for full v2 independence.
static const uint32_t V2_TILEGFX_SHADOW_SIZE = 0x10000;
// Shadow animation data — copy of animation bytecode segment (ds:0x2E67).
// Contains 21-byte anim records + bytecodes. Read by VM, not normally modified.
static const uint32_t V2_ANIMDATA_SHADOW_SIZE = 0x10000;
// Shadow GS segment — tile mask data (ds:0x2E61).
// Used by sub_1c8f1 / v2_draw_flagged_tiles for masked tile rendering.
static const uint32_t V2_GS_SHADOW_SIZE = 0x10000;
// Shadow GS tile data segment (ds:0x2E5D).
// Contains per-tile lookup data (8 bytes per tile). Used by sub_173c7 to build FS.
// Loaded from bg_chunk (word_2AAC5) during level init.
// SEPARATE from ds:0x2E61 (masks) — different segment, different data.
static const uint32_t V2_GS_TILEDATA_SIZE = 0x10000;
// Shadow sound data segment (ds:0x2E6B).
// Sound sequences read by sound opcodes (0x02, 0x04, 0xD5, 0xD7).
static const uint32_t V2_SOUND_SHADOW_SIZE = 0x10000;
// Shadow chunk buffer segment (ds:0x2E77).
// Large multi-purpose buffer: animation bytecodes (from sub_116ae) + intro chunk data.
// Original allocation: 0x2ABA paragraphs = 175,392 bytes (~171KB).
// sub_10E85 normalizes es:di across 64KB segment boundaries within this allocation.
// For v2 linear shadow: single contiguous buffer, offset = (es - base_seg) * 16 + di.
static const uint32_t V2_CHUNK_SHADOW_SIZE = 0x2ABA0; // 0x2ABA * 16 = 175,392 bytes
// Shadow sprite data buffer — for decompressed sprite graphics.
// Decompression (anim cmd 0x34DC) writes here instead of real game memory.
// v2_draw_sprites reads from here when available.
// Max: 128 sub-sprites × 1152 bytes each = 147KB.
// Indexed by absolute address (segment*16 + offset).
// We use a map-like approach: track which addresses have shadow data.
static const uint32_t V2_SPRITE_SHADOW_SIZE = 256 * 1024; // 256KB

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
extern uint16_t v2_current_ds_val;
#ifndef V2_ONLY
extern uint8_t v2_vm_shadow_ds[V2_DS_IMAGE_SIZE];   // the segment and the bytes behind it (v2_gamestate.h)
#endif
extern uint8_t v2_vm_shadow_tilemap[V2_TILEMAP_SHADOW_SIZE];
extern bool v2_tilemap_shadow_valid;
extern uint8_t v2_vm_shadow_tilegfx[V2_TILEGFX_SHADOW_SIZE];
extern bool v2_tilegfx_shadow_valid;
extern uint8_t v2_vm_shadow_animdata[V2_ANIMDATA_SHADOW_SIZE];
extern bool v2_animdata_shadow_valid;
extern uint8_t v2_vm_shadow_gs[V2_GS_SHADOW_SIZE];
extern bool v2_gs_shadow_valid;
extern uint8_t v2_vm_shadow_gs_tiledata[V2_GS_TILEDATA_SIZE];
extern bool v2_gs_tiledata_valid;
extern uint8_t v2_vm_shadow_sound[V2_SOUND_SHADOW_SIZE];
extern uint8_t v2_vm_shadow_chunk[V2_CHUNK_SHADOW_SIZE];
extern bool v2_chunk_shadow_valid;
extern bool v2_fs_shadow_valid;
extern uint8_t v2_sprite_shadow[V2_SPRITE_SHADOW_SIZE];
extern uint32_t v2_sprite_shadow_base;
extern bool v2_sprite_shadow_active;
extern bool v2_replay_verify_active;
extern uint8_t * v2_vm_real_ds_ptr;
uint16_t v2_get_alloc_size_para(uint16_t seg_val);
uint16_t v2_para_advance_10e85(uint16_t es_in, uint16_t di_in);   // sub_10e85: es behind a load that ended at es:di
uint16_t v2_alloc_recorded_10d9f(uint16_t paragraphs);
void v2_alloc_segments_12ab8(GameState& g);
extern bool v2_shadow_initialized;
