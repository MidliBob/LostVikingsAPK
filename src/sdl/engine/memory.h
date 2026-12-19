// memory.h — what memory.cpp gives the other files: the engine's memory: the shadow DS and the level's segments, the
// segment resolver, the replay of the original's DOS allocations.
#pragma once
#include <cstdint>

// Shadow of DS segment (animation table + globals): the full 64KB DS segment.
constexpr uint32_t V2_VM_SHADOW_SIZE = 0x10000;

// V2 VM shadow DS — 64KB copy of DS segment, written by v2 VM opcodes.
// Used by v2 renderer when V2_RENDER_FROM_SHADOW is defined.
uint8_t* v2_vm_get_shadow_ds();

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
uint8_t* v2_resolve_segment(uint16_t seg, uint8_t* shadow_ds = nullptr);

// Called from asm.cpp's INT 21h/48h handler after each successful DosMemAlloc: the returned segment and the 16-byte
// MCB header DOS wrote before it (replayed into the shadow buffers, so the comparisons see no MCB diffs).
void v2_record_alloc(uint16_t seg, const uint8_t* mcb_ptr);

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
extern uint8_t v2_vm_shadow_ds[V2_VM_SHADOW_SIZE];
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
uint16_t v2_alloc_recorded_10d9f(uint16_t paragraphs);
void v2_alloc_segments_12ab8(uint8_t* s);
extern bool v2_shadow_initialized;
