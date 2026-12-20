// memory.cpp — the engine's memory: the shadow DS and the level's segments, the segment resolver, the replay of the
// original's DOS allocations.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "engine/memory.h"
#include "app/lvx.h"
#include "engine/fntest.h"
#include "engine/resources.h"
#include "engine/sound.h"
#include "v2_ail.h"   // the driver's timbre cache: the last of the original's allocations (v2_far_run)
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_render_funcs.h"

uint16_t v2_current_ds_val; // DS segment value for rendering calls

// ============================================================================
// V2 VM shadow state — complete copy of DS region used by animation VM.
// Copied from real DS at frame start. VM reads/writes operate on shadow.
// This ensures v2 VM is fully independent from the original VM.
// ============================================================================

// Shadow of DS segment (animation table + globals).
// Covers ds:0x0000 to ds:0x1C00 — all animation fields + globals.
// V2_VM_SHADOW_SIZE (0x10000, the full 64KB DS segment) is defined in engine/memory.h.
uint8_t v2_vm_shadow_ds[V2_VM_SHADOW_SIZE];
uint8_t v2_vm_shadow_tilemap[V2_TILEMAP_SHADOW_SIZE];
bool v2_tilemap_shadow_valid = false;
uint8_t v2_vm_shadow_tilegfx[V2_TILEGFX_SHADOW_SIZE];
bool v2_tilegfx_shadow_valid = false;
uint8_t v2_vm_shadow_animdata[V2_ANIMDATA_SHADOW_SIZE];
bool v2_animdata_shadow_valid = false;
uint8_t v2_vm_shadow_gs[V2_GS_SHADOW_SIZE];
bool v2_gs_shadow_valid = false;
uint8_t v2_vm_shadow_gs_tiledata[V2_GS_TILEDATA_SIZE];
bool v2_gs_tiledata_valid = false;
uint8_t v2_vm_shadow_sound[V2_SOUND_SHADOW_SIZE];

static bool v2_sound_shadow_valid = false;
uint8_t v2_vm_shadow_chunk[V2_CHUNK_SHADOW_SIZE];
bool v2_chunk_shadow_valid = false;

// Shadow FS segment — render tilemap (ds:0x2E69).
// Built from ES (tilemap) + GS (tile masks) by sub_173c7.
// Used by VGA rendering (sub_16dd9). v2 rendering doesn't read from it,
// but maintaining it for state consistency.
uint8_t v2_vm_shadow_fs[V2_FS_SHADOW_SIZE]; // non-static: accessed from seg000 ring compare (the size constant: engine/memory.h)
bool v2_fs_shadow_valid = false;
uint8_t v2_sprite_shadow[V2_SPRITE_SHADOW_SIZE];
uint32_t v2_sprite_shadow_base = 0; // base address of shadow region
bool v2_sprite_shadow_active = false;

bool v2_replay_verify_active = false; // when true, resolve_segment uses real memory

// ============================================================================
// V2 Segment Resolver — maps segment:offset to shadow buffer pointers.
// In standalone mode, segment values are fake (assigned by v2_alloc_segments_12ab8).
// This function maps them to the correct shadow buffer + offset.
// ============================================================================
// fn-test hook (wave A, cmd14 unit): the anim decompressor writes through
// [slot+0x94D]/[0x B4D] segment fields; when a unit points them at the game
// DS segment, the oracle writes into its own DS image (compared byte-for-
// byte), and v2 must write into ITS scratch DS — not the m2c fallback zone
// (which is the oracle's restored image). Zero = off.
uint16_t v2_fntest_ds_seg_override = 0;
uint8_t* v2_fntest_ds_seg_ptr = nullptr;

uint8_t* v2_resolve_segment(uint16_t seg, uint8_t* shadow_ds) {
    if (v2_fntest_ds_seg_override && seg == v2_fntest_ds_seg_override && v2_fntest_ds_seg_ptr)
        return v2_fntest_ds_seg_ptr;
    if (v2_replay_verify_active && v2_m2c_base) {
        return v2_m2c_base + (uint32_t)seg * 16;
    }
    if (!shadow_ds) shadow_ds = v2_vm_shadow_ds;
    // Check each shadow segment by comparing with stored DS value.
    // ORDER MATTERS: narrow ranges first, wide ranges last.
    // Sprite segment: range [base .. base + 0x700 paragraphs]
    uint16_t sprite_base = v2gs(shadow_ds).seg_sprite();
    if (sprite_base && seg >= sprite_base && seg < (uint16_t)(sprite_base + 0x700)) {
        return v2_sprite_shadow + (uint32_t)(seg - sprite_base) * 16;
    }
    // Exact segment matches
    if (seg == v2gs(shadow_ds).seg_tilegfx()) return v2_vm_shadow_tilegfx;
    if (seg == v2gs(shadow_ds).seg_gs()) return v2_vm_shadow_gs;
    if (seg == v2gs(shadow_ds).seg_tiledata()) return v2_vm_shadow_gs_tiledata;
    if (seg == v2gs(shadow_ds).seg_tilemap()) return v2_vm_shadow_tilemap;
    if (seg == v2gs(shadow_ds).seg_fs()) return v2_vm_shadow_fs;
    if (seg == v2gs(shadow_ds).seg_anim()) return v2_vm_shadow_animdata;
    // Sound buffer alias: 0xE47-paragraph buffer at ds:0x992C contains chunks 1+2+3 (orig
    // sub_111f8). Any seg in [base, base+0xE47) maps to offset within shadow_sound.
    // Covers ds:0x2E6F (chunk 2 start), ds:0x2E6D (chunk 3 start), ds:0x2E6B (after).
    {
        uint16_t snd_base = v2gs(shadow_ds).seg_sound_base();
        if (snd_base && seg >= snd_base && seg < (uint16_t)(snd_base + 0xE47)) {
            return v2_vm_shadow_sound + (uint32_t)(seg - snd_base) * 16;
        }
    }
    if (seg == v2gs(shadow_ds).seg_sound()) return v2_vm_shadow_sound;
    // Animdata: range [base .. base + 0xC00 paragraphs] (for normalized pointers)
    uint16_t anim_base = v2gs(shadow_ds).seg_anim();
    if (anim_base && seg >= anim_base && seg < (uint16_t)(anim_base + 0xC00)) {
        return v2_vm_shadow_animdata + (uint32_t)(seg - anim_base) * 16;
    }
    // Chunk buffer: range [base .. base + 0x2ABA paragraphs] — LAST (widest range)
    uint16_t chunk_base = v2gs(shadow_ds).seg_chunk();
    if (chunk_base && seg >= chunk_base && seg < (uint16_t)(chunk_base + 0x2ABA)) {
        static int chunk_dbg = 0;
        if (chunk_dbg < 3) {
            chunk_dbg++;
            printf("V2-RESOLVE-CHUNK: seg=0x%04X chunk_base=0x%04X off=0x%X\n",
                   seg, chunk_base, (uint32_t)(seg - chunk_base) * 16);
        }
        return v2_vm_shadow_chunk + (uint32_t)(seg - chunk_base) * 16;
    }
    // Fallback to original emulated memory if available
    if (v2_m2c_base) {
#ifdef V2_ONLY
        // V2_ONLY: the fallback lands in the static-EXE snapshot buffer.
        // Static addresses (< 0x29F00: seg001 text, CS tables) are valid data;
        // a DYNAMIC segment here means the shadow resolve failed and the
        // caller reads zeros — make that visible instead of silent.
        if ((uint32_t)seg * 16 >= V2_EXE_STATIC_SIZE) {
            static int fb_dyn = 0;
            if (fb_dyn < 10) {
                fb_dyn++;
                printf("V2-RESOLVE-FALLBACK(V2_ONLY): dynamic seg 0x%04X not in "
                       "shadow tables — returning snapshot zeros [%d/10]\n", seg, fb_dyn);
            }
        }
#endif
        return v2_m2c_base + (uint32_t)seg * 16;
    }
    printf("V2-RESOLVE: unknown segment 0x%04X!\n", seg);
    return nullptr;
}
uint8_t* v2_vm_real_ds_ptr = nullptr; // for verification — set by init_shadow_early

// ============================================================================
// The game's memory as the 8086 addresses it (v2_far_run and the readers built on it, engine/memory.h).
//
// The original makes ten allocations, all at start-up, none freed before its quit to DOS (loc_10E35): nine in
// sub_12AB8 (INT 21h/48h through sub_10D9F, eips 2ABBh..2B62h) and the sound driver's timbre cache in the driver's
// init (sub_10D96, eip 7612h: (size >> 4) + 1 paragraphs, the size the driver's fn99 returned to ds:9942h). DOS
// carves them one after another out of the free memory behind the program (shrunk to its own size at 2956h, INT
// 21h/4Ah), each behind its 16-byte memory control block, so in the original's memory they lie in this order:
//
//     tile graphics | GS masks | GS tile data | tile map | FS | sprites | sound arena | chunk buffer | animation data
//     | timbre cache
//
// (the sound arena only with the sound on — sub_12AB8 skips it when both mute words carry bit 15). A far address is
// resolved by walking that chain: the block the segment lies in, then for every block's worth the offset is past its
// end the control block and the bytes of the next. The segment values themselves do not matter — test mode replays
// the original's, the game build numbers its own without the control blocks' paragraphs — only the order and the
// sizes do.
//
// The control block of an allocation, as the original's side writes it (src/runtime/memmgr.cpp DosMemAlloc): 4Dh,
// owner 0001h, the size in paragraphs, eleven zero bytes. test mode checks every recorded one against that
// (v2_record_alloc), and after the init compares the walk around every allocation's end with the original's own
// memory (verify/ds_verify.cpp v2_vm_verify_far_seams). A store into a control block stays (g_dos_mcb): the
// original's heap is corrupt from there on, which only its exit finds out — v2 keeps the bytes for whoever reads
// them back.
//
// What is not modelled reads as 0 and says so: the memory behind the last allocation (free DOS memory — whatever the
// machine left there), and the driver's image at the head of the sound arena is the blob as loaded — the mirror's
// driver works on a copy of it (v2_ail_interp.cpp), the original's in place.
// ============================================================================
uint32_t v2_sprite_loaded_end = 0;

namespace {
struct V2DosBlock {
    uint16_t seg_at;       // the DS word holding the block's segment
    uint16_t paragraphs;   // the size the original asks for; 0 = the timbre cache, sized by ds:9942h
    uint8_t* buf;          // v2's buffer of the block
};
enum { V2_DOS_SPRITE = 5, V2_DOS_CACHE = 9, V2_DOS_BLOCKS = 10 };
const V2DosBlock g_dos_blocks[V2_DOS_BLOCKS] = {
    { DS_SEG_TILEGFX,    0x8B8,  v2_vm_shadow_tilegfx     },   // 2ABBh
    { DS_SEG_GS,         0x200,  v2_vm_shadow_gs          },   // 2AC4h
    { DS_SEG_TILEDATA,   0x360,  v2_vm_shadow_gs_tiledata },   // 2ACDh
    { DS_SEG_TILEMAP,    0x313,  v2_vm_shadow_tilemap     },   // 2AD6h
    { DS_SEG_FS,         0xC08,  v2_vm_shadow_fs          },   // 2ADFh
    { DS_SEG_SPRITE,     0x700,  v2_sprite_shadow         },   // 2AE8h
    { DS_SEG_SOUND_BASE, 0xE47,  v2_vm_shadow_sound       },   // 2AFDh (sound on)
    { DS_SEG_CHUNK,      0x2ABA, v2_vm_shadow_chunk       },   // 2B4Ah
    { DS_SEG_ANIM,       0xC00,  v2_vm_shadow_animdata    },   // 2B62h
    { DS_XMI_BUF_PTR,    0,      nullptr                  },   // 7612h: the timbre cache (v2_ail_cache_data)
};
// every buffer holds its block whole
static_assert(0x8B8 * 16 <= V2_TILEGFX_SHADOW_SIZE && 0x200 * 16 <= V2_GS_SHADOW_SIZE && 0x360 * 16 <= V2_GS_TILEDATA_SIZE &&
              0x313 * 16 <= V2_TILEMAP_SHADOW_SIZE && 0xC08 * 16 <= V2_FS_SHADOW_SIZE && 0x700 * 16 <= V2_SPRITE_SHADOW_SIZE &&
              0xE47 * 16 <= V2_SOUND_SHADOW_SIZE && 0x2ABA * 16 <= V2_CHUNK_SHADOW_SIZE && 0xC00 * 16 <= V2_ANIMDATA_SHADOW_SIZE,
              "a shadow buffer is smaller than the original's allocation");
// a block's segment and size in bytes as the DS has them now; 0 bytes = not allocated
uint32_t v2_dos_block(int b, const uint8_t* ds, uint16_t* seg) {
    const V2DosBlock& k = g_dos_blocks[b];
    *seg = *(const uint16_t*)(ds + k.seg_at);
    if (*seg == 0) return 0;
    if (b != V2_DOS_CACHE) return (uint32_t)k.paragraphs * 16u;
    const uint16_t size = *(const uint16_t*)(ds + DS_SOUND_FIELD_942);          // the driver's cache size (fn99)
    return size ? ((uint32_t)(size >> 4) + 1u) * 16u : 0;                       // sub_10D96: shr bx,4 / inc bx
}
// the control block of block b, an allocation of that many bytes: as the original's side writes it, or as a far
// store left it
uint8_t g_dos_mcb[V2_DOS_BLOCKS][16];
bool    g_dos_mcb_stored[V2_DOS_BLOCKS];
uint8_t* v2_dos_mcb(int b, uint32_t bytes, bool write) {
    if (g_dos_mcb_stored[b]) return g_dos_mcb[b];
    static thread_local uint8_t fresh[V2_DOS_BLOCKS][16];                       // a reader's copy: nothing shared is touched
    uint8_t* mcb = write ? g_dos_mcb[b] : fresh[b];
    const uint16_t paragraphs = (uint16_t)(bytes >> 4);
    memset(mcb, 0, 16);
    mcb[0] = 0x4D; mcb[1] = 0x01;
    mcb[3] = (uint8_t)paragraphs; mcb[4] = (uint8_t)(paragraphs >> 8);
    if (write) g_dos_mcb_stored[b] = true;
    return mcb;
}
// The byte at seg:off (off = 10000h: the byte behind the segment's 64K, for the high byte of a word at FFFFh); run =
// how many bytes from there lie in the same buffer. nullptr = not modelled.
uint8_t* v2_far_locate(uint16_t seg, uint32_t off, uint8_t* ds, uint32_t* run, bool write) {
    if (v2_fntest_ds_seg_override && seg == v2_fntest_ds_seg_override && v2_fntest_ds_seg_ptr) {
        if (off >= 0x10000u) return nullptr;                                    // the unit's scratch DS: 64K, nothing behind it
        *run = 0x10000u - off;
        return v2_fntest_ds_seg_ptr + off;
    }
    if (v2_replay_verify_active && v2_m2c_base) {                               // the replay runs on the original's own memory
        *run = off < 0x10000u ? 0x10000u - off : 1;
        return v2_m2c_base + (uint32_t)seg * 16u + off;
    }
    if (!ds) ds = v2_vm_shadow_ds;
    int b = -1; uint16_t base = 0; uint32_t bytes = 0;
    for (int i = 0; i < V2_DOS_BLOCKS; i++) {
        uint16_t s0; const uint32_t n = v2_dos_block(i, ds, &s0);
        if (n && seg >= s0 && (uint32_t)(seg - s0) * 16u < n) { b = i; base = s0; bytes = n; break; }
    }
    if (b < 0) {
        // not one of the allocations: the program's own image — v2_resolve_segment's last resort, the original's
        // flat memory in test mode, the static image of the executable in the game build (1 MB)
        if (!v2_m2c_base) return nullptr;
        const uint32_t lin = (uint32_t)seg * 16u + off;
#ifdef V2_ONLY
        if (lin >= 0x100000u) return nullptr;
        *run = 0x100000u - lin;
#else
        *run = 0x10000u;
#endif
        return v2_m2c_base + lin;
    }
    uint32_t x = (uint32_t)(seg - base) * 16u + off;
    for (;;) {
        uint8_t* buf = g_dos_blocks[b].buf; uint32_t held = bytes;
        if (b == V2_DOS_SPRITE) {                                               // v2's sprite segment holds what was loaded
            const uint32_t loaded = v2_sprite_loaded_end < V2_SPRITE_SHADOW_SIZE ? v2_sprite_loaded_end : V2_SPRITE_SHADOW_SIZE;
            if (loaded > held) held = loaded;
        } else if (b == V2_DOS_CACHE) {
            buf = v2_ail_cache_data(nullptr);
        }
        if (x < held) { *run = held - x; return buf + x; }
        x -= bytes;                                                             // past the block as DOS sized it
        int nb = -1; uint16_t s1; uint32_t nbytes = 0;
        for (int i = b + 1; i < V2_DOS_BLOCKS && nb < 0; i++) { nbytes = v2_dos_block(i, ds, &s1); if (nbytes) nb = i; }
        if (nb < 0) return nullptr;                                             // behind the last allocation
        if (x < 16) { *run = 16 - x; return v2_dos_mcb(nb, nbytes, write) + x; }
        x -= 16;
        b = nb; bytes = nbytes;
    }
}
}  // namespace

// an address v2 does not model: a byte that reads 0 and keeps no store
static uint8_t* v2_far_nowhere(uint16_t seg, uint32_t off) {
    static int said = 0;
    if (said < 10) { said++; fprintf(stderr, "V2-FAR: %04X:%04X lies outside the memory v2 models — it reads as 0, a store there is lost [%d/10]\n", seg, off, said); }
    static thread_local uint8_t nowhere;
    nowhere = 0;
    return &nowhere;
}

uint8_t* v2_far_run(uint16_t seg, uint16_t off, uint32_t* run, bool write, uint8_t* shadow_ds) {
    uint32_t in_buffer = 0;
    uint8_t* p = v2_far_locate(seg, off, shadow_ds, &in_buffer, write);
    if (!p) { *run = 1; return v2_far_nowhere(seg, off); }
    const uint32_t to_wrap = 0x10000u - off;                                   // the offset wraps behind FFFFh
    *run = in_buffer < to_wrap ? in_buffer : to_wrap;
    return p;
}

uint8_t v2_far_get(uint16_t seg, uint16_t off, uint8_t* shadow_ds) {
    uint32_t run = 0;
    return *v2_far_run(seg, off, &run, false, shadow_ds);
}

uint16_t v2_far_get16(uint16_t seg, uint16_t off, uint8_t* shadow_ds) {
    uint32_t run = 0;
    const uint8_t* hi = v2_far_locate(seg, (uint32_t)off + 1u, shadow_ds, &run, false);
    if (!hi) hi = v2_far_nowhere(seg, (uint32_t)off + 1u);
    return (uint16_t)(v2_far_get(seg, off, shadow_ds) | (*hi << 8));
}

const uint8_t* v2_far_read(uint16_t seg, uint16_t off, uint32_t n, uint8_t* scratch, uint8_t* shadow_ds) {
    uint32_t run = 0;
    const uint8_t* p = v2_far_run(seg, off, &run, false, shadow_ds);
    if (run >= n) return p;                                                    // one buffer, no wrap: in place
    for (uint32_t done = 0; done < n; ) {
        if (done) p = v2_far_run(seg, (uint16_t)(off + done), &run, false, shadow_ds);
        const uint32_t take = run < n - done ? run : n - done;
        memcpy(scratch + done, p, take);
        done += take;
    }
    return scratch;
}

// Task #37: mirror of the orig INT9 line eip 0x647F-0x6483 —
//   ax = ds:[si-0x7198] (si = scancode*2); word_2876C = ax.
// Fired from the SDL KEYDOWN handler for EVERY key press (typematic repeats
// included — DOS hardware repeat re-sent make codes, and the password
// bytecode polls/clears ds:0x028C per character). The LUT itself is the
// ORIGINAL static table read from DS (letters/digits → ASCII, ENTER/SPACE →
// 0x81, non-character keys → 0), never hardcoded here.
// fn-test (#62): the delivery unit runs without the barrier channel that
// normally publishes the real-DS segment — expose a setter.
void v2_fntest_set_current_ds(uint16_t v) { v2_current_ds_val = v; }
// Sprite-shadow window for unit 70's dest-content compare (loop writes from
// offset 0; also lets the runner 0xCC-baseline / porch-corrupt the window).
uint8_t* v2_fntest_sprite_shadow_win(uint32_t off) {
    return (off < V2_SPRITE_SHADOW_SIZE) ? v2_sprite_shadow + off : nullptr;
}

// sub_12ab8: segment allocation + initial data load.
// Original: 9× sub_10d9f (DOS INT 21h/48h = alloc memory), then chunk decompressions.
// For v2: shadow buffers already allocated. Write segment addresses to DS, load chunks.
// DosMemAlloc replay: original records results, v2 replays them in order.
struct V2McbSnap {
    uint16_t alloc_seg;     // segment returned by DosMemAlloc (data segment)
    uint16_t size_para;     // m_size from MCB (block size in 16-byte paragraphs)
    uint8_t  mcb_bytes[16]; // MCB header bytes at linear ((seg-1)*16)..((seg-1)*16+15)
};
static uint16_t v2_alloc_record[64];
static V2McbSnap v2_mcb_snaps[64];
static int v2_alloc_record_count = 0;
static int v2_mcb_snap_count = 0;
static int v2_alloc_replay_idx = 0;

// Called from asm.cpp INT 21h/48h handler after each successful DosMemAlloc.
// Records both the returned data segment AND the 16-byte MCB header that DOS
// just wrote at (seg-1)*16. v2 replays MCB into shadow buffers via
// v2_apply_mcb_snapshots() so DS-comparison sees no spurious diffs from MCBs
// that alias into shadow GS_tiledata / FS / tilemap regions.
void v2_record_alloc(uint16_t seg, const uint8_t* mcb_ptr) {
    if (v2_alloc_record_count < 64) {
        v2_alloc_record[v2_alloc_record_count++] = seg;
    }
    if (v2_mcb_snap_count < 64 && mcb_ptr) {
        v2_mcb_snaps[v2_mcb_snap_count].alloc_seg = seg;
        // MCB layout (DOS): byte m_type, word m_psp, word m_size, ... — size at offset 3.
        // Use memcpy to avoid unaligned-read UB on aarch64 (offset 3 is odd).
        uint16_t sz_para;
        memcpy(&sz_para, mcb_ptr + 3, sizeof(sz_para));
        v2_mcb_snaps[v2_mcb_snap_count].size_para = sz_para;
        memcpy(v2_mcb_snaps[v2_mcb_snap_count].mcb_bytes, mcb_ptr, 16);
        v2_mcb_snap_count++;
        // the control block v2_far_get models for an allocation: 4Dh, owner 0001h, the size, zeros
        uint8_t modelled[16] = { 0x4D, 0x01, 0x00, (uint8_t)sz_para, (uint8_t)(sz_para >> 8) };
        if (memcmp(modelled, mcb_ptr, 16) != 0)
            fprintf(stderr, "V2-MCB: the original's control block of %04X (%04X paragraphs) is not the modelled one: "
                    "%02X %02X %02X %02X %02X ...\n", seg, sz_para, mcb_ptr[0], mcb_ptr[1], mcb_ptr[2], mcb_ptr[3], mcb_ptr[4]);
    }
}

// Returns the recorded allocation size (in 16-byte paragraphs) for a given segment,
// or 0 if no allocation was recorded for that segment.
uint16_t v2_get_alloc_size_para(uint16_t seg_val) {
    for (int j = 0; j < v2_mcb_snap_count; j++)
        if (v2_mcb_snaps[j].alloc_seg == seg_val) return v2_mcb_snaps[j].size_para;
    return 0;
}

// Apply recorded MCB snapshots into v2 shadow buffers.
// Strategy: each shadow buffer X corresponds to a DosMemAlloc'd segment with a known
// size (the alloc request from v2_alloc_segments_12ab8). MCB at (alloc_seg-1)*16 falls into
// shadow Y iff (Y.seg * 16) <= mcb_lin < (Y.seg + Y.alloc_size_para) * 16.
// We derive Y.alloc_size_para from the recorded MCB's m_size field (since the alloc
// for shadow Y is one of the v2_mcb_snaps with that alloc_seg).
void v2_apply_mcb_snapshots(uint8_t* shadow_ds) {
    struct ShadowSeg { uint16_t ds_off; uint8_t* buf; const char* name; };
    ShadowSeg segs[] = {
        {DS_SEG_TILEGFX, v2_vm_shadow_tilegfx,    "tilegfx"},
        {DS_SEG_GS, v2_vm_shadow_gs,         "gs_masks"},
        {0x2E5D, v2_vm_shadow_gs_tiledata,"gs_tiledata"},
        {DS_SEG_TILEMAP, v2_vm_shadow_tilemap,    "tilemap"},
        {DS_SEG_FS, v2_vm_shadow_fs,         "fs"},
        {DS_SEG_ANIM, v2_vm_shadow_animdata,   "animdata"},
        {0x2E6B, v2_vm_shadow_sound,      "sound"},
    };
    auto find_alloc_size = [&](uint16_t seg_val) -> uint16_t {
        for (int j = 0; j < v2_mcb_snap_count; j++)
            if (v2_mcb_snaps[j].alloc_seg == seg_val) return v2_mcb_snaps[j].size_para;
        return 0;
    };
    for (int i = 0; i < v2_mcb_snap_count; i++) {
        uint16_t mcb_seg = (uint16_t)(v2_mcb_snaps[i].alloc_seg - 1);
        uint32_t mcb_lin = (uint32_t)mcb_seg * 16;
        for (auto& s : segs) {
            uint16_t seg_val = *(uint16_t*)(shadow_ds + s.ds_off);
            if (seg_val == 0) continue;
            uint16_t size_para = find_alloc_size(seg_val);
            if (size_para == 0) continue;  // unknown size — can't bound check safely
            uint32_t base_lin = (uint32_t)seg_val * 16;
            uint32_t end_lin  = base_lin + (uint32_t)size_para * 16;
            if (mcb_lin >= base_lin && mcb_lin + 16 <= end_lin) {
                uint32_t off = mcb_lin - base_lin;
                memcpy(s.buf + off, v2_mcb_snaps[i].mcb_bytes, 16);
                fprintf(stderr, "V2-MCB-APPLY: alloc_seg=%04X(size=%04Xpara) mcb_seg=%04X → shadow_%s[0x%04X..+15]\n",
                        v2_mcb_snaps[i].alloc_seg, v2_mcb_snaps[i].size_para,
                        mcb_seg, s.name, (uint16_t)off);
                break;
            }
        }
    }
}

// v2 wrapper: returns next recorded allocation result.
// B4 verify: cross-check v2's requested paragraphs vs orig's recorded MCB size.
// Catches regressions in alloc-size constants (sub_12ab8 chunks, sound init etc.)
// that would let v2 silently get a smaller-than-expected segment → overflow on write.
uint16_t v2_alloc_recorded_10d9f(uint16_t paragraphs) {
    if (v2_alloc_replay_idx < v2_alloc_record_count) {
        uint16_t seg = v2_alloc_record[v2_alloc_replay_idx++];
        uint16_t orig_size = v2_get_alloc_size_para(seg);
        if (orig_size != 0 && orig_size != paragraphs) {
            static int _logged = 0;
            if (_logged++ < 10) {
                fprintf(stderr, "V2-ALLOC-SIZE-MISMATCH[idx=%d]: seg=%04X orig_size=%04Xpara v2_request=%04Xpara (delta=%+d)\n",
                    v2_alloc_replay_idx - 1, seg, orig_size, paragraphs,
                    (int)paragraphs - (int)orig_size);
            }
        }
        return seg;
    }
#ifdef V2_ONLY
    // V2_ONLY: orig didn't run, no recorded allocations. Synthesize sequential
    // segments. v2_resolve_segment uses these as keys to map seg→shadow buffer
    // (compares with shadow[0x2E5F], 0x2E69, etc). Just need NON-ZERO + UNIQUE.
    static uint16_t v2_synth_seg = 0x1000;
    uint16_t seg = v2_synth_seg;
    v2_synth_seg += paragraphs;
    fprintf(stderr, "V2: v2_alloc_recorded_10d9f(%04X) → synth seg=%04X\n", paragraphs, seg);
    return seg;
#else
    // Fallback: no recorded value yet (shouldn't happen if original ran first)
    fprintf(stderr, "V2: v2_alloc_recorded_10d9f(%04X) — no recorded alloc available!\n", paragraphs);
    return 0;
#endif
}

void v2_alloc_segments_12ab8(uint8_t* s) {
    // Original: sub_10d9f(bx) = INT 21h/48h: allocate bx paragraphs, returns segment in ax.
    // v2 calls sub_10d9f (DosMemAlloc wrapper) to get the same segment addresses.
    // Uses v2_alloc_recorded_10d9f which replays allocation results recorded by original.
    v2gs(s).seg_tilegfx(v2_alloc_recorded_10d9f(0x8B8));   // tilegfx
    v2gs(s).seg_gs(v2_alloc_recorded_10d9f(0x200));   // GS masks
    v2gs(s).seg_tiledata(v2_alloc_recorded_10d9f(0x360));   // GS tiledata
    v2gs(s).seg_tilemap(v2_alloc_recorded_10d9f(0x313));   // tilemap
    v2gs(s).seg_fs(v2_alloc_recorded_10d9f(0xC08));   // FS
    v2gs(s).seg_sprite(v2_alloc_recorded_10d9f(0x700));   // sprites

    // Sound driver check: if !(ds:0x302 & ds:0x304 & 0x8000)
    // Original allocates sound driver buffer, decompresses 3 sound chunks, inits AIL.
    // For v2: AIL not used. Copy sound-related DS fields from real DS if available.
    if (!(v2gs(s).music_mute() & v2gs(s).sfx_mute() & 0x8000)) {
        // sub_10d9f(0xE47) → ds:0x992C (sound driver buffer base seg)
        uint16_t sound_buf_seg = v2_alloc_recorded_10d9f(0xE47);
        v2gs(s).seg_sound_base(sound_buf_seg);
        v2gs(s).sound_init_92a(0);

        // Mirror orig flow (seg000:6458-6480): allocate one buffer, decompress 3 chunks
        // sequentially with sub_10E85 normalization (es += (di>>4)+1, di=0) between.
        // shadow_sound mirrors that 0xE47-paragraph buffer; offsets 0..0xE470 contain
        // chunk1+pad+chunk2+pad+chunk3+pad. ds:0x2E6F/0x2E6D/0x2E6B point to chunk
        // boundaries (chunk2-start, chunk3-start, after-chunk3) so sub_177bb / verify
        // can resolve them via segment alias.
        uint16_t base86B6 = v2gs(s).sound_card();
        uint16_t base86B8 = v2gs(s).music_card();
        // Layout cursor in BYTES within shadow_sound; converted to paragraphs for seg.
        uint32_t cur_off = 0;
        // Chunk 1: 0x1C7 + ds:0x86B6 → at offset 0 (sound driver)
        uint16_t chunk1_seg = sound_buf_seg + (uint16_t)(cur_off >> 4);
        uint32_t sz1 = v2_read_chunk((uint16_t)(0x1C7 + base86B6),
                                      v2_vm_shadow_sound + cur_off,
                                      V2_SOUND_SHADOW_SIZE - cur_off);
        v2_chunk_sizes_by_seg[chunk1_seg] = sz1;  // mirror orig chunk_sizes record
        // sub_10E85 normalize: cur_off += ((sz1 + 15) & ~15) + 16 (= (di>>4)+1 paragraphs)
        // sub_10E85 mirror: es += (di >> 4) + 1, di = 0. di was decomp_size, es base was cur_off>>4.
        // New cur_off (bytes) = ((sz >> 4) + 1) * 16 = (sz & ~15) + 16, plus prior cur_off.
        cur_off = (cur_off + sz1) & ~15u;
        cur_off += 16;
        v2gs(s).seg_sound3((uint16_t)(sound_buf_seg + (cur_off >> 4)));
        // Chunk 2: 0x20C + ds:0x86B8 (sound bank)
        uint16_t chunk2_seg = sound_buf_seg + (uint16_t)(cur_off >> 4);
        uint32_t sz2 = v2_read_chunk((uint16_t)(0x20C + base86B8),
                                      v2_vm_shadow_sound + cur_off,
                                      V2_SOUND_SHADOW_SIZE - cur_off);
        v2_chunk_sizes_by_seg[chunk2_seg] = sz2;
        cur_off = (cur_off + sz2) & ~15u;
        cur_off += 16;
        v2gs(s).seg_sound2((uint16_t)(sound_buf_seg + (cur_off >> 4)));
        // Chunk 3: 0x207 + ds:0x86B8
        uint16_t chunk3_seg = sound_buf_seg + (uint16_t)(cur_off >> 4);
        uint32_t sz3 = v2_read_chunk((uint16_t)(0x207 + base86B8),
                                      v2_vm_shadow_sound + cur_off,
                                      V2_SOUND_SHADOW_SIZE - cur_off);
        v2_chunk_sizes_by_seg[chunk3_seg] = sz3;
        cur_off = (cur_off + sz3) & ~15u;
        cur_off += 16;
        v2gs(s).seg_sound((uint16_t)(sound_buf_seg + (cur_off >> 4)));
        v2_sound_shadow_valid = true;
    }

    // sub_10d9f(0x2ABA) → ds:0x2E77 (chunk buffer)
    v2gs(s).seg_chunk(v2_alloc_recorded_10d9f(0x2ABA));
    v2gs(s).anim_init_off(0);
    v2gs(s).anim_ptr_hi(v2gs(s).seg_chunk());
    v2gs(s).anim_ptr_lo(0);

    // sub_10d9f(0xC00) → ds:0x2E67 (animdata)
    v2gs(s).seg_anim(v2_alloc_recorded_10d9f(0xC00));
    // Decompress chunk 0x1C6 → animdata
    // ds:0x2E71 = 0x1C6 (current template chunk ID)
    v2gs(s).template_chunk(0x1C6);
    { uint32_t tsz = v2_read_chunk(0x1C6, v2_vm_shadow_animdata, V2_ANIMDATA_SHADOW_SIZE);
      v2_gen_tmpl_check(0x1C6, v2_vm_shadow_animdata, tsz); }
    v2_animdata_shadow_valid = true;

    // Decompress chunks 4..0xE → DS (level lookup tables)
    // chunk 4 → ds:0x2E7D, chunk 5 → ds:0x317D, ..., chunk 0xE → ds:0x507D
    {
        static const struct { uint16_t chunk; uint16_t offset; } level_tables[] = {
            {4, 0x2E7D}, {5, 0x317D}, {6, 0x347D}, {7, 0x377D},
            {8, 0x3A7D}, {9, 0x3D7D}, {0xA, 0x407D}, {0xB, 0x437D},
            {0xC, 0x467D}, {0xD, 0x497D}, {0xE, 0x507D},
        };
        for (auto& t : level_tables) {
            v2_read_chunk(t.chunk, s + t.offset, 0x10000 - t.offset, s);  // ds_ctx (class #22)
        }
    }

    // Decompress chunk 2 → ds:0x687D (password/level select table)
    v2_read_chunk(2, s + 0x687D, 0x10000 - 0x687D, s);  // ds_ctx (class #22)

    // V2_PWD_DUMP=1: dump the password table (37 levels × 4 bytes at
    // ds:0x85A5..0x8639; orig sub_12829 reads them with mask 0x7F → ASCII).
    // Handy when planning record.sh scenarios that need level passwords.
    if (getenv("V2_PWD_DUMP")) {
        fprintf(stderr, "V2-PWD-TABLE:\n");
        for (int lvl = 0; lvl < 37; lvl++) {
            uint16_t off = 0x85A5 + lvl * 4;
            char pw[5] = {0};
            for (int i = 0; i < 4; i++) pw[i] = s[off + i] & 0x7F;
            fprintf(stderr, "  level %2d (0x%02X): '%c%c%c%c'  raw=%02X %02X %02X %02X\n",
                lvl, lvl, pw[0], pw[1], pw[2], pw[3],
                s[off], s[off+1], s[off+2], s[off+3]);
        }
    }

    // Post-chunk init: "STRT" marker + VGA/rendering constants
    // Original: lines 6454-6478 in seg000 (eip 0x2C12..0x2CA2)
    v2gs(s).pw_chars(0, 0x53); // 'S'
    v2gs(s).pw_chars(1, 0x54); // 'T'
    v2gs(s).pw_chars(2, 0x52); // 'R'
    v2gs(s).pw_chars(3, 0x54); // 'T'
    v2gs(s).spec_mask_27c(0x800);
    v2gs(s).spec_mask_282(0x200);
    v2gs(s).spec_mask_286(0x100);
    v2gs(s).spec_mask_284(0x400);
    v2gs(s).spec_mask_28c(0x400);
    v2gs(s).spec_mask_226(0x20);
    v2gs(s).spec_mask_27a(0x20);
    v2gs(s).spec_mask_290(0x10);
    v2gs(s).spec_mask_27e(0x10);
    v2gs(s).spec_mask_1ee(0x1000);
    v2gs(s).spec_mask_21e(0x1000);
    v2gs(s).spec_mask_260(0x2000);
    v2gs(s).spec_mask_20a(0x2000);
    v2gs(s).spec_mask_22a(0x80);
    v2gs(s).spec_mask_22e(0x8000);
    v2gs(s).spec_mask_25e(0x8000);
    v2gs(s).spec_mask_224(0x8000);
    v2gs(s).spec_mask_288(0x8000);
    v2gs(s).spec_mask_210(0x40);
    v2gs(s).spec_mask_22c(0x4000);

    // Apply DOS MCB headers into shadow buffers — DosMemAlloc placed MCBs at
    // (alloc_seg-1)*16 in m2c flat memory, which aliases into shadow buffers
    // via raddr_(seg, off) mapping. Without this, GS-FULL/FS-FULL verify shows
    // sparse 'M'/PSP/size byte diffs that are actually DOS plumbing, not game data.
    v2_apply_mcb_snapshots(s);
}

// fn-test unit sub_11204: dispatcher mirror — 0xCC-baseline every v2 dest
// buffer the four branches can touch, then run v2_load_level_data.
uint8_t* v2_vm_get_shadow_gs_tiledata() { return v2_vm_shadow_gs_tiledata; }

// Shadow state management
// (v2_vm_real_ds_ptr is defined above)
bool v2_shadow_initialized = false;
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

uint16_t v2_para_advance_10e85(uint16_t es_in, uint16_t di_in) {
    return (uint16_t)(es_in + (di_in >> 4) + 1);
}
void v2_fntest_reset_v2_dac(void) { memset(v2_dac_shadow, 0, 768); }
uint8_t* v2_fntest_dac_shadow_ptr(void) { return v2_dac_shadow; }
// Sync shadow DS from real DS for rendering. Called right before v2_draw_tiles/sprites.
// Copies all game-loop-updated fields that the renderer needs but v2 VM doesn't produce.
void v2_vm_sync_for_render() {
    // PERSISTENT shadow — NO memcpy. Renderer reads from shadow as-is.
    // Shadow DS, tilemap, tilegfx maintained by v2 game loop.
}

// Accessor for shadow DS — used by v2 renderer when V2_RENDER_FROM_SHADOW is enabled.
uint8_t* v2_vm_get_shadow_ds() {
    return v2_vm_shadow_ds;
}

// Accessor for real DS pointer (orig m2c DS) — used by headless dump etc.
uint8_t* v2_vm_get_real_ds() {
    return v2_vm_real_ds_ptr;
}

uint8_t* v2_vm_get_shadow_tilemap() {
    return v2_vm_shadow_tilemap;
}

bool v2_vm_is_tilemap_shadow_valid() {
    return v2_tilemap_shadow_valid;
}

uint8_t* v2_vm_get_shadow_tilegfx() {
    return v2_vm_shadow_tilegfx;
}

bool v2_vm_is_tilegfx_shadow_valid() {
    return v2_tilegfx_shadow_valid;
}

uint8_t* v2_vm_get_shadow_animdata() { return v2_vm_shadow_animdata; }
bool v2_vm_is_animdata_shadow_valid() { return v2_animdata_shadow_valid; }
uint8_t* v2_vm_get_shadow_gs() { return v2_vm_shadow_gs; }
bool v2_vm_is_gs_shadow_valid() { return v2_gs_shadow_valid; }
uint8_t* v2_vm_get_shadow_sound() { return v2_vm_shadow_sound; }
bool v2_vm_is_sound_shadow_valid() { return v2_sound_shadow_valid; }
uint8_t* v2_vm_get_shadow_chunk() { return v2_vm_shadow_chunk; }
bool v2_vm_is_chunk_shadow_valid() { return v2_chunk_shadow_valid; }

uint8_t* v2_vm_get_shadow_sprite(uint32_t linear_addr) {
    if (!v2_sprite_shadow_active) return nullptr;
    if (linear_addr < v2_sprite_shadow_base) return nullptr;
    uint32_t off = linear_addr - v2_sprite_shadow_base;
    if (off >= V2_SPRITE_SHADOW_SIZE) return nullptr;
    return v2_sprite_shadow + off;
}
