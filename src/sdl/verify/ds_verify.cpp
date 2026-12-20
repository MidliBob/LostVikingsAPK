// ds_verify.cpp — the DS and segment comparisons of test mode, and the skip set they share.
#include <cstdint>
#include <cstdio>
#include "verify/ds_verify.h"
#include "debug/probes.h"
#include "engine/camera.h"
#include "engine/fntest.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/vm_core.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "headless/headless_dump.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_hash_hot.h"   // (IV) -O2 island for the replay-verify hash kernels
#include "v2_render_funcs.h"
#include "verify/judge.h"
#include "verify/psnap.h"

// ============================================================================
// Verify skip ranges — table-driven for centralization (closes tasks #92-102).
//
// Each entry: [start, end] inclusive byte offsets in DS to exclude from
// v2_ds_hash comparison + per-byte init verify. Reasons documented per entry.
//
// PREVIOUSLY in tasks but NOW IN-SYNC (no skip needed — fix moved to mirror):
//   #92  ds:0x2E5C..0x2E7C DosMemAlloc seg addrs → v2_record_alloc mirrors
//   #93  ds:0x2E6A..0x2E70 sound seg ptrs (sub_10E85) → same mechanism
//   #96  ds:0x8638..0x863C PRNG seed → v2_vm_op_55 reads/writes shadow ds:0x8639
//   #101 ds:0xA398..0xA39C VGA page flip counter → v2_ds_modify_mutex atomic
// These ranges DO still appear in init-time skip (v2_ds_init_extra_skips) because
// they diverge at sub_11080 init before mirror mechanisms catch up.
// ============================================================================
struct VerifySkip {
    uint16_t start;
    uint16_t end;       // inclusive
    const char* reason;
};

static const VerifySkip v2_ds_skip_ranges[] = {
    // DOS/BIOS system state (not VM-controlled — host environment)
    {0x86AC, 0x86B0, "DOS INT 24h vector (#94)"},
    {0x86D0, 0x86D0, "BIOS checksum (#95)"},
    // Input layer — render thread async update mirrors orig INT9 ISR (#83/#105)
    {0x86DC, 0x86DE, "word_30bbc/30bbe input layer (orig INT9 async race)"},
    // {DS_LAST_CHAR,0x028D} skip REMOVED (#37b): the letter channel is now a
    // frame-boundary snap (sdl_int9_char_pending), both DS get it at one point.
    // VGA hardware state
    {0x9300, 0x9300, "VGA mode byte (#97)"},
    // Sound system — v2 doesn't fully replicate AIL/XMI
    {0x9934, 0x9934, "XMI buffer pointer (#99 sub_10E85 normalize, not in v2)"},
    {0x98E4, 0x9950, "AIL sound driver state (#98/#100/#102 merged)"},
    // VGA page-flip / vsync counter — render-thread async update
    {DS_VSYNC_COUNT, DS_VSYNC_COUNT, "word_3287C VGA interrupt race — orig pending, v2 clears immediate"},
    // Sound segment pointers — sub_10E85 normalize results (v2 doesn't mirror)
    {0x2E6A, 0x2E70, "sound segment pointers (#93 partial — sub_10E85 result fields)"},
};

// Bitmap cache over the static skip table (task #36): the linear range scan
// cost 30% of total CPU inside v2_ds_hash (16384 dwords × ~40 ranges × 2
// hashes per opcode). The table is static const — build the byte-granular
// lookup once; every caller (dword-step hash, byte/word-step verify loops)
// gets bit-identical answers.
// (IV) bitmap + interval walk now live in v2_hash_hot.cpp (-O2 island) —
// same table, same byte-granular answers. This wrapper keeps the old name
// for every byte/word-step verify loop.
static inline void v2_ds_skip_ensure() {
    static bool built = false;
    if (built) return;
    static V2hRange rs[sizeof(v2_ds_skip_ranges) / sizeof(v2_ds_skip_ranges[0])];
    for (size_t k = 0; k < sizeof(v2_ds_skip_ranges) / sizeof(v2_ds_skip_ranges[0]); k++) {
        rs[k].start = v2_ds_skip_ranges[k].start;
        rs[k].end   = v2_ds_skip_ranges[k].end;
    }
    v2h_skip_build(rs, (int)(sizeof(rs) / sizeof(rs[0])));
    built = true;
}
bool v2_ds_hash_skip(uint32_t i) {
    v2_ds_skip_ensure();
    return v2h_ds_skip(i);
}
// The verify skip set for the V2_DSHASH=2 diagnostic (v2_render_funcs.cpp): the same
// byte-granular answers as every verify loop gets.
bool v2_ds_verify_skip(uint32_t i) { return v2_ds_hash_skip(i); }

// ============================================================================
// Audio slot leak detector (B2).
// Proactively detects stale handles in DS slot table (ds:0x990C..0x991E)
// BEFORE the FRAME_BEGIN cleanup hides them. Frame-level signal is much faster
// than ear-test for catching bugs like the elevator/platform sound regression
// (#126): a slot holding handle X where X is no longer active in the pool means
// the natural-end of that SFX wasn't propagated back to DS by the AIL ISR
// (which SDL port can't replicate without race). Reports also when the count
// of "DS-tracked slots" disagrees with "pool active SFX count" — net leak.
// Per-slot persistence counter flags chronic leaks (>60 frames stale).
// ============================================================================
static const uint16_t v2_audio_slot_h_off[4] = {0x990E, 0x9910, 0x9912, 0x9914};
static const uint16_t v2_audio_slot_s_off[4] = {0x9918, 0x991A, 0x991C, 0x991E};

// Per-(side, slot) stale-frame counters: side=0 real, 1=shadow. Reset on clear.
[[maybe_unused]] static int v2_audio_stale_streak[2][4] = {{0}};
// Per-(side, slot) one-shot first-leak log gate.
[[maybe_unused]] static bool v2_audio_first_leak_logged[2][4] = {{false}};

// #79: v2_verify_audio_slots (SDL-pool leak checker) removed with the pools —
// the native driver owns slot lifecycle; the DS-vs-DS symmetry check remains.

// Symmetry verify: orig + v2 DS slot tables must show identical staleness pattern
// (same handles in same slots, same active/stale state). If diverged, v2's cleanup
// logic isn't synced with orig's DS slot state. Called once at FRAME_BEGIN after
// individual side verifies. Only meaningful in test mode. Caller passes both
// pointers.
void v2_verify_audio_slots_symmetry(uint8_t* real_ds, uint8_t* shadow_ds, int frame) {
    if (!real_ds || !shadow_ds) return;
    v2_judge_add(V2_JS_AUDIO_SLOTS);
    for (int i = 0; i < 4; i++) {
        uint16_t r_h = *(uint16_t*)(real_ds   + v2_audio_slot_h_off[i]);
        uint16_t s_h = *(uint16_t*)(shadow_ds + v2_audio_slot_h_off[i]);
        uint16_t r_s = *(uint16_t*)(real_ds   + v2_audio_slot_s_off[i]);
        uint16_t s_s = *(uint16_t*)(shadow_ds + v2_audio_slot_s_off[i]);
        if (r_h != s_h || r_s != s_s) {
            static bool _logged[4] = {false};
            if (!_logged[i]) {
                _logged[i] = true;
                fprintf(stderr, "V2-AUDIO-ASYMMETRY[f%d]: slot=%d real(h=%04X,s=%04X) != shadow(h=%04X,s=%04X)\n",
                    frame, i, r_h, r_s, s_h, s_s);
#ifdef HEADLESS
                char buf[128];
                snprintf(buf, sizeof(buf), "slot=%d real(h=%04X,s=%04X) shadow(h=%04X,s=%04X)", i, r_h, r_s, s_h, s_s);
                headless_dump_divergence("audio-sym", frame, buf);
#endif
            }
        }
    }
}
int v2_fntest_ds_skip(uint32_t addr) {
    return v2_ds_hash_skip(addr) ? 1 : 0;
}

// ============================================================================
// ============================================================================
// Post-game-loop verification functions
// ============================================================================

// The far walk against the original's own memory (engine/memory.h v2_far_get). Around the end of every allocation
// the original made — its last 32 bytes, the control block DOS put behind it, the first 32 bytes of the next
// allocation — the byte the mirror finds at a far address must be the original's at that address: the order of the
// allocations, their sizes and the control blocks between them are what the walk models. Once, after the init — the
// allocations never move. Behind the last allocation lies free memory: only its own last bytes are compared.
static void v2_vm_verify_far_seams() {
    static const uint16_t seg_words[] = { DS_SEG_TILEGFX, DS_SEG_GS, DS_SEG_TILEDATA, DS_SEG_TILEMAP, DS_SEG_FS,
                                          DS_SEG_SPRITE, DS_SEG_SOUND_BASE, DS_SEG_CHUNK, DS_SEG_ANIM };
    if (!v2_m2c_base) return;
    int diffs = 0;
    for (uint16_t word : seg_words) {
        const uint16_t seg = *(uint16_t*)(v2_vm_real_ds_ptr + word);
        const uint16_t paragraphs = seg ? v2_get_alloc_size_para(seg) : 0;
        if (!paragraphs) continue;
        const bool has_next = v2_get_alloc_size_para((uint16_t)(seg + paragraphs + 1)) != 0;
        const uint16_t tail = (uint16_t)(seg + paragraphs - 2);   // 32 bytes before the allocation's end
        const int n = has_next ? 32 + 16 + 32 : 32;
        v2_judge_add(V2_JS_FAR_SEAMS, (uint64_t)n);
        for (int k = 0; k < n; k++) {
            const uint8_t orig = v2_m2c_base[(uint32_t)tail * 16u + (uint32_t)k];
            const uint8_t mine = v2_far_get(tail, (uint16_t)k, v2_vm_shadow_ds);
            if (orig == mine) continue;
            if (diffs < 16)
                fprintf(stderr, "V2-FAR-SEAM: %04X:%04X — byte %d from 32 before the end of the allocation at %04X (%04X paragraphs): orig=%02X v2=%02X\n",
                        tail, k, k, seg, paragraphs, orig, mine);
            diffs++;
        }
    }
    if (diffs) {
        fprintf(stderr, "V2-FAR-SEAM: %d bytes differ\n", diffs);
#ifdef HEADLESS
        char buf[64]; snprintf(buf, sizeof(buf), "%d bytes around the allocations' ends", diffs);
        headless_dump_divergence("far-seam", 0, buf);
#endif
    }
}

// Post-init verification: compare ALL segments after init, before game loop.
void v2_vm_verify_after_init(uint16_t ds_val) {
    if (!v2_vm_real_ds_ptr || !v2_shadow_initialized) return;
    v2_judge_add(V2_JS_AFTER_INIT);
    uint8_t* real = v2_vm_real_ds_ptr;
    uint8_t* shadow = v2_vm_shadow_ds;
    printf("V2-INIT-VERIFY: shadow 92F7=%04X 92F9=%04X 92FB=%04X\n",
           v2gs(shadow).page_draw(), v2gs(shadow).page_shown(), v2gs(shadow).page_bg());
    printf("V2-INIT-VERIFY: real   92F7=%04X 92F9=%04X 92FB=%04X\n",
           v2gs(real).page_draw(), v2gs(real).page_shown(), v2gs(real).page_bg());
    printf("V2-INIT-VERIFY: Comparing all segments after init...\n");
    int ds_diffs = 0;
    int ds_expected = 0;
    // Init-time extra skip ranges (in addition to v2_ds_skip_ranges).
    // These diverge at INIT only (before alloc tracking / op_55 / mutex fixes
    // catch up). Per-frame verify (v2_ds_hash) covers them via mirror mechanisms.
    static const VerifySkip v2_ds_init_extra_skips[] = {
        {0x2E5C, 0x2E7C, "segment addresses (fake seq vs DOS-alloc) — wider than runtime 0x2E6A..0x2E70"},
        {0x8638, 0x863C, "PRNG seed dword_30b19 (time() vs INT21/2Ch)"},
        // 0xA39C in main skip table — runtime VGA interrupt race covers init too
        {0xA39A, 0xA39A, "render counter neighbor (race at init)"},
        {0x1354, 0x1354, "obj 0 active/code_seg low word (fake vs real seg)"},
        {0x1356, 0x1356, "obj 0 active/code_seg high word"},
    };
    auto is_skipped = [&](uint32_t off) -> bool {
        for (const auto& r : v2_ds_skip_ranges)
            if (off >= r.start && off <= r.end) return true;
        for (const auto& r : v2_ds_init_extra_skips)
            if (off >= r.start && off <= r.end) return true;
        return false;
    };
    for (uint32_t i = 0; i < 0x10000; i += 2) {
        if (*(uint16_t*)(real + i) != *(uint16_t*)(shadow + i)) {
            if (is_skipped(i)) { ds_expected++; continue; }
            // ---- Unexpected diffs ----
            if (ds_diffs < 30)
                printf("  DS[0x%04X]: real=0x%04X shadow=0x%04X\n",
                       (uint16_t)i, *(uint16_t*)(real+i), *(uint16_t*)(shadow+i));
            ds_diffs++;
        }
    }
    printf("  DS: %d unexpected diffs, %d expected diffs\n", ds_diffs, ds_expected);

    auto cmp_seg = [&](const char* name, uint8_t* shadow_buf, uint32_t size, uint16_t ds_addr) {
        uint16_t seg = *(uint16_t*)(real + ds_addr);
        if (!seg || !v2_m2c_base) { printf("  %s: segment=0 (skip)\n", name); return; }
        uint8_t* real_buf = v2_m2c_base + (uint32_t)seg * 16;
        int diffs = 0;
        for (uint32_t i = 0; i < size; i += 2) {
            if (*(uint16_t*)(real_buf + i) != *(uint16_t*)(shadow_buf + i)) diffs++;
        }
        printf("  %s: %d diffs (seg=0x%04X)\n", name, diffs, seg);
    };
    // Compare segments using ALLOC sizes (not full 64KB — reading past alloc hits adjacent segments)
    cmp_seg("TILEMAP", v2_vm_shadow_tilemap, 0x3130, DS_SEG_TILEMAP);       // 0x313 para
    cmp_seg("TILEGFX", v2_vm_shadow_tilegfx, 0x8B80, DS_SEG_TILEGFX);       // 0x8B8 para
    cmp_seg("ANIMDATA", v2_vm_shadow_animdata, 0xC000, DS_SEG_ANIM);      // 0xC00 para
    cmp_seg("GS", v2_vm_shadow_gs, 0x2000, DS_SEG_GS);                  // 0x200 para
    // shadow_sound now mirrors full 0xE47-paragraph buffer at ds:0x992C, not just chunk 3.
    cmp_seg("SOUND", v2_vm_shadow_sound, 0xE470, 0x992C);            // 0xE47 para
    cmp_seg("CHUNK", v2_vm_shadow_chunk, V2_CHUNK_SHADOW_SIZE, DS_SEG_CHUNK); // 0x2ABA para
    cmp_seg("GS_TILEDATA", v2_vm_shadow_gs_tiledata, 0x3600, 0x2E5D); // 0x360 para
    printf("  v2_vm_tile_dirty_13fc2 calls: %d\n", v2_13fc2_count);
    // FS detailed diffs — dump first 20, track range
    {
        uint16_t seg = v2gs(real).seg_fs();
        if (seg && v2_m2c_base) {
            uint8_t* rb = v2_m2c_base + (uint32_t)seg * 16;
            int cnt = 0;
            uint32_t first_diff = 0xFFFF, last_diff = 0;
            int total = 0;
            int real_nonzero = 0, shadow_nonzero = 0;
            for (uint32_t i = 0; i < 0xC080; i += 2) {
                uint16_t rv = *(uint16_t*)(rb+i);
                uint16_t sv = *(uint16_t*)(v2_vm_shadow_fs+i);
                if (rv != sv) {
                    total++;
                    if (i < first_diff) first_diff = i;
                    if (i > last_diff) last_diff = i;
                    if (rv != 0) real_nonzero++;
                    if (sv != 0) shadow_nonzero++;
                    if (cnt < 20) {
                        printf("  FS[0x%04X]: real=%04X shadow=%04X\n",
                               (uint16_t)i, rv, sv);
                    }
                    cnt++;
                }
            }
            printf("  FS diffs: total=%d range=[0x%04X..0x%04X] real_nonzero=%d shadow_nonzero=%d\n",
                   total, (uint16_t)first_diff, (uint16_t)last_diff, real_nonzero, shadow_nonzero);
            // Check: cols and rows
            uint16_t fs_cols = v2gs(real).map_bp();
            uint16_t fs_rows = v2gs(real).map_height();
            uint16_t stride = v2gs(real).fs_page_stride();
            printf("  FS layout: cols=%d rows=%d used=%d stride=0x%04X\n",
                   fs_cols, fs_rows, fs_rows*fs_cols*8, stride);
        }
    }
    // FS: v2_scroll_init_173c7 fills rows*cols*8 bytes. Rest is VGA 3-page data (sub_16ded).
    // Compare only the portion v2 fills: rows * (cols*4 + cols*4) = rows * cols * 8.
    {
        uint16_t fs_cols = v2gs(shadow).map_bp();
        uint16_t fs_rows = v2gs(shadow).map_height();
        uint32_t fs_used = (uint32_t)fs_rows * fs_cols * 8;
        if (fs_used > 0xC080) fs_used = 0xC080;
        cmp_seg("FS(used)", v2_vm_shadow_fs, fs_used, DS_SEG_FS);
        // Also show total for reference
        cmp_seg("FS(total)", v2_vm_shadow_fs, 0xC080, DS_SEG_FS);
    }
    // Full DS compare: shadow vs real
    {
        int ds_diffs = 0;
        for (uint32_t i = 0; i < 0x10000; i += 2) {
            uint16_t rv = *(uint16_t*)(real + i);
            uint16_t sv = *(uint16_t*)(shadow + i);
            if (rv != sv) {
                if (v2_ds_hash_skip(i)) continue;  // centralized skip list
                if (ds_diffs < 50) {
                    printf("V2-INIT-DS: 0x%04X: real=%04X shadow=%04X\n", (uint16_t)i, rv, sv);
                }
                ds_diffs++;
            }
        }
        printf("V2-INIT-DS: total diffs=%d\n", ds_diffs);
    }
    v2_vm_verify_far_seams();
    printf("V2-INIT-VERIFY: Done.\n");
}

// #1: Full DS compare after game loop (sub_1386b..sub_1064b)
void v2_vm_verify_game_loop(uint16_t ds_val) {
    if (!v2_vm_real_ds_ptr) return;
    v2_hw_wp_drain(); // drain HW watchpoint right before comparison
    uint8_t* real = v2_vm_real_ds_ptr;
    uint8_t* shadow = v2_vm_shadow_ds;
    static int gl_err = 0;
    static int gl_frame = 0;
    gl_frame++;
    if (!v2_frame_active) {
        printf("V2-GAMELOOP[%d]: SKIPPED (transition frame, v2_frame_active=false) real_level=0x%04X shadow_level=0x%04X real_0334=0x%04X shadow_0334=0x%04X\n",
               gl_frame, v2gs(real).level(), v2gs(shadow).level(),
               v2gs(real).frame_flags(), v2gs(shadow).frame_flags());
        return;
    }
    v2_judge_add(V2_JS_GAMELOOP);
    for (uint32_t i = 0; i < 0x10000 && gl_err < 200; i += 2) {
        uint16_t rv = *(uint16_t*)(real + i);
        uint16_t sv = *(uint16_t*)(shadow + i);
        if (rv != sv) {
            if (v2_ds_hash_skip(i)) continue;  // centralized skip list
            printf("V2-GAMELOOP[%d]: DS DIFF at 0x%04X: real=0x%04X shadow=0x%04X\n",
                   gl_frame, (uint16_t)i, rv, sv);
            // On FIRST ever diff, dump VM post-state for debugging
            { static bool _first_diff = false;
              if (!_first_diff) { _first_diff = true;
                fprintf(stderr, "V2-FIRST-DIFF[f%d]: addr=0x%04X real=%04X shadow=%04X level=%04X\n",
                    gl_frame, (uint16_t)i, rv, sv, v2gs(shadow).level());
                // Dump nearby DS for context
                for (int j = -4; j <= 4; j += 2) {
                    uint16_t a = (uint16_t)(i + j);
                    fprintf(stderr, "  DS[%04X]: real=%04X shadow=%04X\n", a,
                        *(uint16_t*)(real + a), *(uint16_t*)(shadow + a));
                }
#ifdef HEADLESS
                char buf[160];
                snprintf(buf, sizeof(buf), "addr=0x%04X real=%04X v2=%04X (level=0x%04X)",
                    (uint16_t)i, rv, sv, v2gs(shadow).level());
                headless_dump_divergence("gameloop", gl_frame, buf);
#endif
              }
            }
            gl_err++;
        }
    }
    // Full per-segment compare — shadow_X vs orig m+seg*16, bounded by alloc size.
    // Table-driven: all 7 segments use same helper (unified step 10).
    // log_zero_period: > 0 enables "0 diffs every N frames" log (for steady-state segs);
    // max_diffs: how many byte diffs to print before truncate; bound is shadow buffer size.
    if (v2_m2c_base) {
        struct SegCmp {
            uint16_t ds_off; uint8_t* buf; uint32_t buf_size; const char* name;
            int max_diffs; int log_zero_period;
        };
        SegCmp segs[] = {
            {DS_SEG_TILEGFX, v2_vm_shadow_tilegfx,     V2_TILEGFX_SHADOW_SIZE,  "TILEGFX",     5,   0},
            {DS_SEG_GS, v2_vm_shadow_gs,          V2_GS_SHADOW_SIZE,       "GS_MASKS",    5,   0},
            {DS_SEG_TILEMAP, v2_vm_shadow_tilemap,     V2_TILEMAP_SHADOW_SIZE,  "TILEMAP",     5,   0},
            {DS_SEG_FS, v2_vm_shadow_fs,          V2_FS_SHADOW_SIZE,       "FS",          5,   0},
            // SOUND: shadow_sound mirrors real ds:0x992C buffer (0xE47 paragraphs of
            // chunks 1+2+3 + sub_10E85 padding), compare from base 0x992C, not 0x2E6B.
            {0x992C, v2_vm_shadow_sound,       V2_SOUND_SHADOW_SIZE,    "SOUND",       5,   0},
            {DS_SEG_ANIM, v2_vm_shadow_animdata,    V2_ANIMDATA_SHADOW_SIZE, "ANIMDATA",   10,  30},
            // GS_TILEDATA: beyond alloc size, real m2c memory contains MCB / adjacent
            // segment data via raddr_ aliasing — bound strictly by alloc size.
            {0x2E5D, v2_vm_shadow_gs_tiledata, V2_GS_TILEDATA_SIZE,     "GS-TILEDATA",10,  30},
        };
        for (size_t si = 0; si < sizeof(segs)/sizeof(segs[0]); si++) {
            auto& s = segs[si];
            uint16_t seg = *(uint16_t*)(real + s.ds_off);
            if (!seg) continue;
            // The sound arena keeps the window the whole function had, its first 200 calls: the arena opens with the
            // driver's image, which the original's driver works in and the mirror's does not (its interpreter instance
            // runs a copy of the blob, v2_ail_interp.cpp) — a standing difference of five lines a frame that also
            // spends the five-line budget of the arena's other parts. The two driver images want a compare of their own.
            if (s.ds_off == 0x992C && gl_frame > 200) continue;
            uint16_t size_para = v2_get_alloc_size_para(seg);
            uint32_t sz = (uint32_t)size_para * 16;
            if (sz == 0 || sz > s.buf_size) sz = s.buf_size;
            uint8_t* rs = v2_m2c_base + (uint32_t)seg * 16;
            int d = 0;
            for (uint32_t i = 0; i < sz && d < s.max_diffs; i++) {
                if (rs[i] != s.buf[i]) {
                    if (d == 0)
                        fprintf(stderr, "V2-GAMELOOP[%d]: %s DIFFS (alloc=%u):\n",
                                gl_frame, s.name, sz);
                    fprintf(stderr, "  %s[0x%04X]: real=%02X shadow=%02X\n",
                            s.name, (uint16_t)i, rs[i], s.buf[i]);
                    d++;
                }
            }
            // Periodic 0-diff log (steady-state segs like ANIMDATA / GS_TILEDATA)
            if (d == 0 && s.log_zero_period > 0) {
                static int last_zero_frame[8] = {-1,-1,-1,-1,-1,-1,-1,-1};
                static int zero_count[8] = {0};
                if (last_zero_frame[si] != gl_frame) {
                    last_zero_frame[si] = gl_frame;
                    if ((zero_count[si]++ % s.log_zero_period) == 0)
                        fprintf(stderr, "V2-GAMELOOP[%d]: %s 0 diffs in alloc=%u bytes\n",
                                gl_frame, s.name, sz);
                }
            }
        }
    }
}

// Sub-sprite field verify — compare specific fields for all active sub-sprites
void v2_vm_verify_subsprites(uint16_t ds_val) {
    if (!v2_vm_real_ds_ptr) return;
    uint8_t* r = v2_vm_real_ds_ptr;
    uint8_t* s = v2_vm_shadow_ds;
    static int ss_frame = 0;
    ss_frame++;
    // Only check when we have active objects
    uint16_t te = v2gs(s).obj_count();
    if (te == 0) return;
    v2_judge_add(V2_JS_SUBSPRITES);

    static int ss_errs = 0;
    // Field offsets to check: flags, mode, sprite_base, X, Y
    struct { uint16_t off; const char* name; } fields[] = {
        {OBJ_SPRITE_FLAGS, "flags"}, {OBJ_DIRTY_MODE, "mode"}, {0x054D, "sprite"},
        {OBJ_SPRITE_X, "X"}, {OBJ_SPRITE_Y, "Y"}, {OBJ_SPRITE_OFF, "data_ptr"},
        {OBJ_SPRITE_SEG, "spr_seg"}, {OBJ_SUB_SRC_BASE, "base_off"}, {OBJ_SUB_SRC_SEG, "base_seg"},
    };
    // Check slots 0..0x100 (all possible sub-sprites)
    for (uint16_t slot = 0; slot < 0x100 && ss_errs < 100; slot += 2) {
        uint16_t r_flags = *(uint16_t*)(r + slot + OBJ_SPRITE_FLAGS);
        uint16_t s_flags = *(uint16_t*)(s + slot + OBJ_SPRITE_FLAGS);
        // Only check active sub-sprites (either side has flags != 0)
        if (r_flags == 0 && s_flags == 0) continue;
        for (auto& f : fields) {
            uint16_t rv = *(uint16_t*)(r + slot + f.off);
            uint16_t sv = *(uint16_t*)(s + slot + f.off);
            if (rv != sv) {
                fprintf(stderr, "V2-SS[f%d]: slot=%04X %s: real=%04X shadow=%04X\n",
                    ss_frame, slot, f.name, rv, sv);
                ss_errs++;
            }
        }
    }
}

// FS segment verify — compare shadow FS with real FS
void v2_vm_verify_fs(uint16_t ds_val) {
    if (!v2_vm_real_ds_ptr || !v2_m2c_base) return;
    static int fs_frame = 0;
    fs_frame++;

    uint16_t fs_seg = *(uint16_t*)(v2_vm_real_ds_ptr + DS_SEG_FS);
    if (fs_seg == 0) return;
    v2_judge_add(V2_JS_FS);
    uint8_t* real_fs = v2_m2c_base + ((uint32_t)fs_seg << 4);
    uint8_t* shad_fs = v2_vm_shadow_fs;

    // FS grid: 0x2B columns × 0x19 rows (hardcoded in sub_1DE05), word per tile
    uint16_t cols = 0x2B; // 43 tiles wide
    uint16_t rows = 0x19; // 25 tiles tall
    uint32_t used = (uint32_t)cols * rows * 2;
    if (used > V2_FS_SHADOW_SIZE) used = V2_FS_SHADOW_SIZE;

    int diffs = 0;
    static int fs_errs = 0;
    for (uint32_t i = 0; i < used && fs_errs < 100; i += 2) {
        uint16_t rv = *(uint16_t*)(real_fs + i);
        uint16_t sv = *(uint16_t*)(shad_fs + i);
        if (rv != sv) {
            if (diffs == 0)
                fprintf(stderr, "V2-FS-VERIFY[f%d]: cols=%d rows=%d used=%d seg=%04X\n",
                    fs_frame, cols, rows, used, fs_seg);
            if (diffs < 10)
                fprintf(stderr, "  FS[0x%04X]: real=%04X shadow=%04X\n", (uint16_t)i, rv, sv);
            diffs++;
            fs_errs++;
        }
    }
    if (diffs > 0)
        fprintf(stderr, "V2-FS-VERIFY[f%d]: total diffs=%d\n", fs_frame, diffs);
}

// #2: Collision bits verify after sub_15546: every object's collision word in the mirror right after its sub_15546
// against the original's DS as it was right after its own (step 2 of the post-VM chain's records, verify/psnap.h).
// Called from the mirror's chain (v2_game_loop_post_vm) — the original has finished its whole chain by then, its live
// DS is two steps further. In the POST_VM phase only, as v2_postvm_check_hash: the level-init paths run the same chain
// against no record of theirs.
void v2_vm_verify_collision(uint8_t* shadow) {
    if (!v2_in_phase_post_vm) return;
    uint8_t* real = v2_orig_post_vm_bytes(2);
    if (!real) return;
    v2_judge_add(V2_JS_COLLISION);
    static int coll_err = 0;
    uint16_t table_end = v2gs(real).obj_count();
    for (uint16_t si = 0; (int16_t)si < (int16_t)table_end && coll_err < 20; si += 2) {
        uint16_t r_bits = *(uint16_t*)(real + si + OBJ_COLL_BITS);
        uint16_t s_bits = *(uint16_t*)(shadow + si + OBJ_COLL_BITS);
        if (r_bits != s_bits) {
            fprintf(stderr, "V2-COLLISION[f%d]: obj=%d bits DIFF: real=0x%04X shadow=0x%04X\n", v2_dbg_pre_vm_iter, si, r_bits, s_bits);
#ifdef HEADLESS
            if (coll_err == 0) {
                char buf[96];
                snprintf(buf, sizeof(buf), "after sub_15546: obj=%d collision bits real=%04X v2=%04X", si, r_bits, s_bits);
                headless_dump_divergence("collision", v2_dbg_pre_vm_iter, buf);
            }
#endif
            coll_err++;
        }
    }
}

// #3: Tilemap verify — compare shadow tilemap with real FS segment
void v2_vm_verify_tilemap(uint16_t ds_val) {
    if (!v2_vm_real_ds_ptr || !v2_m2c_base) return;
    uint16_t tile_seg = *(uint16_t*)(v2_vm_real_ds_ptr + DS_SEG_TILEMAP);
    if (tile_seg == 0) return;
    v2_judge_add(V2_JS_TILEMAP);
    uint8_t* real_tm = v2_m2c_base + (uint32_t)tile_seg * 16;
    // Bound by actual alloc size (not shadow buffer size) — reads past alloc hit
    // adjacent segment's MCB header / data, producing m2c flat-memory false positives.
    uint16_t size_para = v2_get_alloc_size_para(tile_seg);
    uint32_t cmp_size = size_para ? (uint32_t)size_para * 16 : V2_TILEMAP_SHADOW_SIZE;
    if (cmp_size > V2_TILEMAP_SHADOW_SIZE) cmp_size = V2_TILEMAP_SHADOW_SIZE;
    static int tm_err = 0;
    for (uint32_t i = 0; i < cmp_size && tm_err < 20; i += 2) {
        uint16_t rv = *(uint16_t*)(real_tm + i);
        uint16_t sv = *(uint16_t*)(v2_vm_shadow_tilemap + i);
        if (rv != sv) {
            printf("V2-TILEMAP: DIFF at 0x%04X: real=0x%04X shadow=0x%04X\n", (uint16_t)i, rv, sv);
            tm_err++;
        }
    }
}

// #4: Object spawn table coverage — objects in viewport should exist in object table
[[maybe_unused]] static void v2_vm_verify_spawn_coverage(uint8_t* shadow) {
    static int spawn_err = 0;
    uint16_t vp_x = v2gs(shadow).viewport_x();
    uint16_t vp_y = v2gs(shadow).viewport_y();
    uint16_t table_end = v2gs(shadow).obj_count();
    for (uint16_t di_off = 0; ; di_off += 0x0E) {
        uint16_t sx = *(uint16_t*)(shadow + di_off + DS_SPAWN_TABLE);
        if (sx == 0xFFFF) break;
        uint16_t sy = *(uint16_t*)(shadow + di_off + (DS_SPAWN_TABLE + 2));
        uint16_t hw = *(uint16_t*)(shadow + di_off + (DS_SPAWN_TABLE + 4));
        uint16_t hh = *(uint16_t*)(shadow + di_off + (DS_SPAWN_TABLE + 6));
        // Check if in viewport (rough)
        if ((int16_t)(sx + hw) < (int16_t)vp_x) continue;
        if ((int16_t)(sx - hw) > (int16_t)(vp_x + v2_view_w)) continue;   // 0x140 = W
        if ((int16_t)(sy + hh) < (int16_t)vp_y) continue;
        if ((int16_t)(sy - hh) > (int16_t)(vp_y + 0xC0)) continue;
        // In viewport — check if spawned
        uint16_t spawn_idx = di_off / 0x0E;
        bool found = false;
        for (uint16_t si = 0; (int16_t)si < (int16_t)table_end; si += 2) {
            if (*(uint16_t*)(shadow + si + OBJ_CODE_SEG) == 0) continue;
            if (*(uint16_t*)(shadow + si + OBJ_ANIM_SUB) == spawn_idx) { found = true; break; }
        }
        if (!found && spawn_err < 10) {
            printf("V2-SPAWN: obj spawn_idx=%d at (%d,%d) in viewport but NOT in object table\n",
                   spawn_idx, sx, sy);
            spawn_err++;
        }
    }
}

// #5: Object table consistency check
void v2_vm_verify_object_consistency(uint8_t* shadow) {
    v2_judge_add(V2_JS_OBJECTS);
    static int obj_err = 0;
    uint16_t table_end = v2gs(shadow).obj_count();
    for (uint16_t si = 0; (int16_t)si < (int16_t)table_end && obj_err < 20; si += 2) {
        if (*(uint16_t*)(shadow + si + OBJ_CODE_SEG) == 0) continue;
        // Bounds check: X_start <= X_end, Y_start <= Y_end
        int16_t x_start = (int16_t)*(uint16_t*)(shadow + si + OBJ_BBOX_X0);
        int16_t x_end = (int16_t)*(uint16_t*)(shadow + si + OBJ_BBOX_X1);
        int16_t y_start = (int16_t)*(uint16_t*)(shadow + si + OBJ_BBOX_Y0);
        int16_t y_end = (int16_t)*(uint16_t*)(shadow + si + OBJ_BBOX_Y1);
        if (x_start > x_end && obj_err < 20) {
            printf("V2-OBJ: obj=%d X bounds inverted: start=%d end=%d\n", si, x_start, x_end);
            obj_err++;
        }
        if (y_start > y_end && obj_err < 20) {
            printf("V2-OBJ: obj=%d Y bounds inverted: start=%d end=%d\n", si, y_start, y_end);
            obj_err++;
        }
        // Sub-sprite range check
        uint16_t ss_count = *(uint16_t*)(shadow + si + OBJ_SUB_COUNT);
        if (ss_count > 0) {
            uint16_t ss_start = *(uint16_t*)(shadow + si + OBJ_SUB_SLOT);
            uint16_t ss_end = *(uint16_t*)(shadow + si + OBJ_SUB_END);
            if (ss_start >= 0x100 || ss_end > 0x100 || ss_start >= ss_end) {
                if (obj_err < 20) {
                    printf("V2-OBJ: obj=%d sub-sprite range invalid: start=0x%X end=0x%X count=%d\n",
                           si, ss_start, ss_end, ss_count);
                    obj_err++;
                }
            }
        }
    }
}

// #6: VGA page state consistency
void v2_vm_verify_page_state(uint8_t* shadow) {
    v2_judge_add(V2_JS_OBJECTS);
    uint16_t p1 = v2gs(shadow).page_shown();
    uint16_t p2 = v2gs(shadow).page_bg();
    static int page_err = 0;
    if (p1 != 0 && p1 != 0x34 && p1 != 0x68 && page_err < 5) {
        printf("V2-PAGE: ds:DS_PAGE_SHOWN = 0x%04X (expected 0/0x34/0x68)\n", p1);
        page_err++;
    }
    if (p2 != 0 && p2 != 0x34 && p2 != 0x68 && page_err < 5) {
        printf("V2-PAGE: ds:DS_PAGE_BG = 0x%04X (expected 0/0x34/0x68)\n", p2);
        page_err++;
    }
}

// #7: Tile graphics verify — compare shadow tilegfx with real segment
static void v2_vm_verify_tilegfx(uint8_t* real_ds) {
    if (!v2_m2c_base) return;
    uint16_t tgfx_seg = v2gs(real_ds).seg_tilegfx();
    if (tgfx_seg == 0) return;
    uint8_t* real_tg = v2_m2c_base + (uint32_t)tgfx_seg * 16;
    uint16_t size_para = v2_get_alloc_size_para(tgfx_seg);
    uint32_t cmp_size = size_para ? (uint32_t)size_para * 16 : V2_TILEGFX_SHADOW_SIZE;
    if (cmp_size > V2_TILEGFX_SHADOW_SIZE) cmp_size = V2_TILEGFX_SHADOW_SIZE;
    static int tg_err = 0;
    for (uint32_t i = 0; i < cmp_size && tg_err < 10; i += 2) {
        if (*(uint16_t*)(real_tg + i) != *(uint16_t*)(v2_vm_shadow_tilegfx + i)) {
            printf("V2-TILEGFX: DIFF at 0x%04X: real=0x%04X shadow=0x%04X\n",
                   (uint16_t)i, *(uint16_t*)(real_tg + i), *(uint16_t*)(v2_vm_shadow_tilegfx + i));
            tg_err++;
        }
    }
}

// #10: Sprite base verify — object sprite_base points to valid resource
static void v2_vm_verify_sprite_bases(uint8_t* shadow) {
    static int spr_err = 0;
    uint16_t table_end = v2gs(shadow).obj_count();
    for (uint16_t si = 0; (int16_t)si < (int16_t)table_end && spr_err < 10; si += 2) {
        if (*(uint16_t*)(shadow + si + OBJ_CODE_SEG) == 0) continue;
        uint16_t sprite_base = *(uint16_t*)(shadow + si + OBJ_SPRITE_BASE);
        // sprite_base should be in the loaded resource table ds:0x12ED
        if (sprite_base == 0) continue; // 0 is valid (no sprite / 0xFFFF chunk)
        bool found = false;
        for (uint16_t rdi = 0; rdi < 0x40; rdi += 2) {
            if (*(uint16_t*)(shadow + rdi + DS_SPRITE_RES_BASE) == sprite_base) { found = true; break; }
        }
        if (!found && spr_err < 10) {
            printf("V2-SPRITE: obj=%d sprite_base=0x%04X not in resource table ds:DS_SPRITE_RES_BASE\n",
                   si, sprite_base);
            spr_err++;
        }
    }
}

// #11: Animation data segment verify (0x2E67) — should be read-only
static void v2_vm_verify_animdata(uint8_t* real_ds) {
    if (!v2_m2c_base || !v2_animdata_shadow_valid) return;
    uint16_t anim_seg = v2gs(real_ds).seg_anim();
    if (anim_seg == 0) return;
    uint8_t* real_ad = v2_m2c_base + (uint32_t)anim_seg * 16;
    uint16_t size_para = v2_get_alloc_size_para(anim_seg);
    uint32_t cmp_size = size_para ? (uint32_t)size_para * 16 : V2_ANIMDATA_SHADOW_SIZE;
    if (cmp_size > V2_ANIMDATA_SHADOW_SIZE) cmp_size = V2_ANIMDATA_SHADOW_SIZE;
    static int ad_err = 0;
    for (uint32_t i = 0; i < cmp_size && ad_err < 10; i += 2) {
        if (*(uint16_t*)(real_ad + i) != *(uint16_t*)(v2_vm_shadow_animdata + i)) {
            printf("V2-ANIMDATA: DIFF at 0x%04X: real=0x%04X shadow=0x%04X\n",
                   (uint16_t)i, *(uint16_t*)(real_ad + i), *(uint16_t*)(v2_vm_shadow_animdata + i));
            ad_err++;
        }
    }
}

// #12: GS segment verify (0x2E61) — tile masks, should be read-only
static void v2_vm_verify_gs(uint8_t* real_ds) {
    if (!v2_m2c_base || !v2_gs_shadow_valid) return;
    uint16_t gs_seg = v2gs(real_ds).seg_gs();
    if (gs_seg == 0) return;
    uint8_t* real_gs = v2_m2c_base + (uint32_t)gs_seg * 16;
    uint16_t size_para = v2_get_alloc_size_para(gs_seg);
    uint32_t cmp_size = size_para ? (uint32_t)size_para * 16 : V2_GS_SHADOW_SIZE;
    if (cmp_size > V2_GS_SHADOW_SIZE) cmp_size = V2_GS_SHADOW_SIZE;
    static int gs_err = 0;
    for (uint32_t i = 0; i < cmp_size && gs_err < 10; i += 2) {
        if (*(uint16_t*)(real_gs + i) != *(uint16_t*)(v2_vm_shadow_gs + i)) {
            printf("V2-GS: DIFF at 0x%04X: real=0x%04X shadow=0x%04X\n",
                   (uint16_t)i, *(uint16_t*)(real_gs + i), *(uint16_t*)(v2_vm_shadow_gs + i));
            gs_err++;
        }
    }
}

// #14: Chunk buffer segment verify (0x2E77)
static void v2_vm_verify_chunk(uint8_t* real_ds) {
    if (!v2_m2c_base || !v2_chunk_shadow_valid) return;
    uint16_t chunk_seg = v2gs(real_ds).seg_chunk();
    if (chunk_seg == 0) return;
    uint8_t* real_ch = v2_m2c_base + (uint32_t)chunk_seg * 16;
    uint16_t size_para = v2_get_alloc_size_para(chunk_seg);
    uint32_t cmp_size = size_para ? (uint32_t)size_para * 16 : V2_CHUNK_SHADOW_SIZE;
    if (cmp_size > V2_CHUNK_SHADOW_SIZE) cmp_size = V2_CHUNK_SHADOW_SIZE;
    static int ch_err = 0;
    for (uint32_t i = 0; i < cmp_size && ch_err < 10; i += 2) {
        if (*(uint16_t*)(real_ch + i) != *(uint16_t*)(v2_vm_shadow_chunk + i)) {
            printf("V2-CHUNK: DIFF at 0x%04X: real=0x%04X shadow=0x%04X\n",
                   (uint16_t)i, *(uint16_t*)(real_ch + i), *(uint16_t*)(v2_vm_shadow_chunk + i));
            ch_err++;
        }
    }
}

// Combined: verify all segments at once.
// Not verified here (intentional gaps):
//   FS-vs-ES cross-check — ES holds raw tile indices (1 word/tile), FS holds
//     RENDERED tile data (4 bytes × 2 rows/tile). Different formats; byte-compare
//     meaningless. Coverage: verify_tilemap (ES) + verify_fs (FS) separately.
//   SOUND segment — v2 doesn't load XMIDI via shadow (SDL audio boundary), chunk_id
//     diverges by design. Game code reads sound seg ONLY in sub_177bb (commented
//     in v2). Coverage: v2_audit_* event-level SFX/music tracking.
void v2_vm_verify_all_segments(uint16_t ds_val) {
    if (!v2_vm_real_ds_ptr) return;
    v2_judge_add(V2_JS_SEGMENTS);
    v2_vm_verify_tilegfx(v2_vm_real_ds_ptr);
    v2_vm_verify_sprite_bases(v2_vm_shadow_ds);
    v2_vm_verify_animdata(v2_vm_real_ds_ptr);
    v2_vm_verify_gs(v2_vm_real_ds_ptr);
    v2_vm_verify_chunk(v2_vm_real_ds_ptr);
}

// #9: Object cross-reference verify — parent/linked object pointers valid
void v2_vm_verify_object_refs(uint8_t* shadow) {
    v2_judge_add(V2_JS_OBJECTS);
    static int ref_err = 0;
    uint16_t table_end = v2gs(shadow).obj_count();
    for (uint16_t si = 0; (int16_t)si < (int16_t)table_end && ref_err < 10; si += 2) {
        if (*(uint16_t*)(shadow + si + OBJ_CODE_SEG) == 0) continue;
        // Check linked object (0x1995)
        uint16_t linked = *(uint16_t*)(shadow + si + OBJ_PARTNER);
        if (linked != 0 && linked < table_end) {
            if (*(uint16_t*)(shadow + linked + OBJ_CODE_SEG) == 0 && ref_err < 10) {
                printf("V2-REF: obj=%d linked=0x%04X points to dead object\n", si, linked);
                ref_err++;
            }
        }
        // Check parent (0x1805)
        uint16_t parent = *(uint16_t*)(shadow + si + OBJ_PARENT);
        if (parent != 0xFFFF && parent < table_end && parent != si) {
            if (*(uint16_t*)(shadow + parent + OBJ_CODE_SEG) == 0 && ref_err < 10) {
                printf("V2-REF: obj=%d parent=0x%04X points to dead object\n", si, parent);
                ref_err++;
            }
        }
    }
}

// Post-VM DS compare: check specific fields that appear as diffs at GAMELOOP
// Universal per-phase DS verify. Call at END of each phase.
// Compares full DS, reports first mismatch with phase name.
int v2_phase_verify_frame = 0;
void v2_phase_verify(const char* phase) {
    // Per-phase divergence trap. Uses generic v2_phase_diverge_trap; watch list and
    // found state are static here so the trap fires once per (address, run).
    static const uint16_t watch[] = { 0x0034, 0x077C, 0x14E4, 0x150C, 0x1764 };
    static bool found[sizeof(watch)/sizeof(watch[0])] = {0};
    char label[64];
    snprintf(label, sizeof(label), "PHASE-%s f%d", phase, v2_phase_verify_frame);
    v2_judge_add(V2_JS_PHASE_TRAP);
    v2_phase_diverge_trap(v2_vm_shadow_ds, label,
                           watch, sizeof(watch)/sizeof(watch[0]), found);
}

// ============================================================================
// Stuck-state + per-frame divergence detector.
// Catches bugs where some DS field is supposed to change over time (counters,
// timers, anim_id transitions) but stays stuck due to off-by-one or wrong
// comparison in a v2 opcode handler. Runs at FRAME_END.
// ============================================================================
void v2_frame_end_verify() {
    if (!v2_vm_real_ds_ptr) return;
    static int _frame = 0; _frame++;
    if (_frame < 5) return; // skip boot transitions
    v2_judge_add(V2_JS_FRAME_END);

    uint8_t* s = v2_vm_shadow_ds;
    uint8_t* r = v2_vm_real_ds_ptr;
    uint16_t lvl = v2gs(s).level();

    // ---- 1) Per-obj anim_id (0x16ED) change tracking ----
    // For each obj 0..2*0xFE, record this frame's anim_id. If shadow vs real
    // diverge at any obj's anim_id, flag (orig advances anim, v2 doesn't or v.v.).
    static uint16_t prev_anim[256] = {0};
    static int anim_stuck_frames[256] = {0};
    static bool anim_diverge_logged[256] = {0};
    for (int oi = 0; oi < 0xFE; oi += 2) {
        uint16_t s_aid = *(uint16_t*)(s + oi + OBJ_ANIM_IDX);
        uint16_t r_aid = *(uint16_t*)(r + oi + OBJ_ANIM_IDX);
        // Divergence: orig has different anim_id than v2 → likely the cutscene
        // controller in orig advanced anim but v2 didn't (or v.v.).
        if (s_aid != r_aid && !anim_diverge_logged[oi]) {
            anim_diverge_logged[oi] = true;
            fprintf(stderr,
              "V2-FE-ANIM-DIVERGE[f%d]: obj=%02X anim_id real=%04X shadow=%04X (lvl=%04X)\n",
              _frame, oi, r_aid, s_aid, lvl);
        }
        // Stuck detector: same anim_id across 60+ frames in shadow but real changed.
        if (s_aid == prev_anim[oi]) anim_stuck_frames[oi]++;
        else anim_stuck_frames[oi] = 0;
        prev_anim[oi] = s_aid;
    }

    // ---- 2) Per-obj accumulator-like counter divergence ----
    // ds:[obj+0x141D] = collision flag, often used as countdown.
    // ds:[obj+0x1715] = frame counter.
    // ds:[obj+0x196D], 0x1945 = velocities.
    // ds:[obj+0x16ED] = anim_id (covered above).
    // Compare each across all obj slots.
    static const uint16_t per_obj_offsets[] = {
        OBJ_ANIM_TABLE,  // collision/counter flag
        OBJ_TIMER,  // frame counter
        OBJ_VEL_Y,  // Y velocity
        OBJ_VEL_X,  // X velocity
        OBJ_PC,  // collision-VM PC
        0x18AD,  // anim PC (per memory)
    };
    static bool per_obj_logged[6][256] = {};
    int field_idx = 0;
    for (uint16_t off : per_obj_offsets) {
        for (int oi = 0; oi < 0xFE; oi += 2) {
            uint16_t sv = *(uint16_t*)(s + oi + off);
            uint16_t rv = *(uint16_t*)(r + oi + off);
            if (sv != rv && !per_obj_logged[field_idx][oi]) {
                per_obj_logged[field_idx][oi] = true;
                fprintf(stderr,
                  "V2-FE-OBJ-DIVERGE[f%d]: obj=%02X +0x%04X real=%04X shadow=%04X (lvl=%04X)\n",
                  _frame, oi, off, rv, sv, lvl);
            }
        }
        field_idx++;
    }

    // ---- 3) Global accumulator (ds:0x8A) divergence ----
    {
        uint16_t sv = v2gs(s).accumulator(), rv = v2gs(r).accumulator();
        static bool logged = false;
        if (sv != rv && !logged) {
            logged = true;
            fprintf(stderr, "V2-FE-ACC-DIVERGE[f%d]: ds:0x8A real=%04X shadow=%04X (lvl=%04X)\n",
              _frame, rv, sv, lvl);
        }
    }

    // ---- 4) Stuck-state detection: per-frame change count for key fields ----
    // If v2 hasn't changed a critical field in N frames during gameplay, log.
    // Helps catch "counter stuck" bugs where v2's opcode never decrements past 1.
    static uint16_t prev_obj_141D[256] = {0};
    static int stuck_141D[256] = {0};
    static bool stuck_141D_logged[256] = {0};
    for (int oi = 0; oi < 0xFE; oi += 2) {
        uint16_t v = *(uint16_t*)(s + oi + OBJ_ANIM_TABLE);
        if (v == prev_obj_141D[oi]) stuck_141D[oi]++;
        else stuck_141D[oi] = 0;
        prev_obj_141D[oi] = v;
        // Flag if stuck for 60+ frames AND value is suspicious (1, 0xFFFF, near-zero non-zero)
        if (stuck_141D[oi] == 60 && (v == 1 || v == 2 || (v != 0 && v < 10)) && !stuck_141D_logged[oi]) {
            stuck_141D_logged[oi] = true;
            fprintf(stderr,
              "V2-FE-STUCK[f%d]: obj=%02X ds:OBJ_ANIM_TABLE=%04X stuck for 60 frames (likely off-by-one counter, lvl=%04X)\n",
              _frame, oi, v, lvl);
        }
    }

    // ---- 5) Per-frame DS hash divergence summary (every 30 frames) ----
    if (_frame % 30 == 0) {
        // Count diff bytes (excluding skip-list addresses)
        int total_diff = 0;
        for (uint32_t i = 0; i < 0x10000; i++) {
            if (v2_ds_hash_skip(i & ~3u)) continue;
            if (s[i] != r[i]) total_diff++;
        }
        if (total_diff > 0) {
            fprintf(stderr, "V2-FE-DS-DIFF[f%d]: %d bytes differ (lvl=%04X)\n",
              _frame, total_diff, lvl);
        }
    }
}
// DS hash for per-opcode comparison.
// Skips ONLY ranges where orig has real DOS/AIL/VGA state that v2 cannot replicate
// (because it stubs those subsystems). Segment-pointer tables now match via
// DosMemAlloc replay (v2_record_alloc), so they are NOT skipped.
// v2_ds_hash_skip & v2_ds_skip_ranges stand at the top of this file, so both
// v2_ds_hash and v2_vm_verify_after_init can reference them.

uint32_t v2_ds_hash(uint8_t* ds) {
    v2_ds_skip_ensure();
    return v2h_ds_hash(ds);   // (IV) -O2 kernel, bit-identical order/polynomial
}

// Per-object slice — fields at scattered offsets, summed via hash for quick localization.
uint32_t v2_obj_hash(uint8_t* ds, uint16_t obj_idx) {
    uint32_t h = 0;
    static const uint16_t offs[] = {
        OBJ_CODE_SEG, OBJ_PC, OBJ_ALT_PC, OBJ_ANIM_TABLE, OBJ_WIDTH, OBJ_HEIGHT, OBJ_BBOX_Y0, OBJ_BBOX_Y1,
        OBJ_BBOX_X0, OBJ_BBOX_X1, OBJ_FLAGS, OBJ_RES_HANDLE, OBJ_RES_COST, OBJ_STATE_IDX, OBJ_CLASS_BITS, OBJ_ANIM_DX,
        OBJ_ANIM_DY, OBJ_SPAWN_POOL, OBJ_ANIM_SUB, OBJ_ANIM_IDX, OBJ_TIMER, OBJ_WORLD_X, OBJ_WORLD_Y, OBJ_VEL_X_MAX,
        OBJ_VEL_Y_MAX, OBJ_TYPE_ID, OBJ_PARENT, OBJ_CHILD, OBJ_SPRITE_BASE, OBJ_STATE_187D, OBJ_STATE_18A5, OBJ_STATE_18CD,
        OBJ_STATE_18F5, 0x191D, OBJ_VEL_X, OBJ_VEL_Y, OBJ_FRAC_X, OBJ_FRAC_Y, OBJ_ANIM_PC, OBJ_SUB_SLOT,
        OBJ_SUB_END, OBJ_SUB_COUNT, OBJ_X_PREV, OBJ_Y_PREV, OBJ_COLL_BITS, OBJ_HALF_W, OBJ_HALF_H,
    };
    for (size_t k = 0; k < sizeof(offs) / sizeof(offs[0]); k++) {
        h = h * 131 + *(uint16_t*)(ds + obj_idx + offs[k]);
    }
    return h;
}

// Bytecode (ES) content hash — hashes anim/code segment data bounded by alloc size.
// Returns 0 if segment not registered via DosMemAlloc (no safe size known).
uint32_t v2_es_hash(uint8_t* ds, uint16_t obj_idx) {
    if (!v2_m2c_base) return 0;
    uint16_t es_seg = *(uint16_t*)(ds + obj_idx + OBJ_CODE_SEG);
    if (!es_seg) return 0;
    uint16_t size_para = v2_get_alloc_size_para(es_seg);
    if (size_para == 0) return 0;          // unknown size — skip (no bounds-safe access)
    uint32_t size_bytes = (uint32_t)size_para * 16;
    if (size_bytes > 0x10000) size_bytes = 0x10000;
    uint8_t* es_ptr = v2_m2c_base + (uint32_t)es_seg * 16;
    return v2h_mem_hash(es_ptr, size_bytes);   // (IV) -O2 kernel
}

// FS render-buffer hash — bounded by alloc size. Reads m2c flat memory.
uint32_t v2_fs_hash(uint8_t* ds) {
    if (!v2_m2c_base) return 0;
    uint16_t fs_seg = v2gs(ds).seg_fs();
    if (!fs_seg) return 0;
    uint16_t size_para = v2_get_alloc_size_para(fs_seg);
    if (size_para == 0) return 0;
    uint32_t size_bytes = (uint32_t)size_para * 16;
    if (size_bytes > 0xC080) size_bytes = 0xC080;
    uint8_t* fs_ptr = v2_m2c_base + (uint32_t)fs_seg * 16;
    return v2h_mem_hash(fs_ptr, size_bytes);   // (IV) -O2 kernel
}

// V2 FS shadow buffer hash.
uint32_t v2_fs_hash_shadow() {
    uint16_t fs_seg = v2gs(v2_vm_shadow_ds).seg_fs();
    if (!fs_seg) return 0;
    uint16_t size_para = v2_get_alloc_size_para(fs_seg);
    if (size_para == 0) return 0;
    uint32_t size_bytes = (uint32_t)size_para * 16;
    if (size_bytes > 0xC080) size_bytes = 0xC080;
    return v2h_mem_hash(v2_vm_shadow_fs, size_bytes);   // (IV) -O2 kernel
}
