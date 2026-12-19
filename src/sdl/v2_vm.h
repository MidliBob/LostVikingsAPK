// v2_vm.h — what v2_vm.cpp gives the other modules: the engine. Its state images (the shadow DS and the level's
// segments), the frame loop with its phases, the input, the view of the loaded level, the level-extension trailer,
// the state image. Three more headers belong to the same file: v2_verify.h (the test build's verification layer and
// the debug probes), v2_vm_fntest.h (the unit wrappers the function tests call), v2_vm_gen.h (what the generated
// executors share with it).
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <SDL2/SDL.h>

struct V2VM;   // v2_vm_gen.h

// =====================================================================================================================
// The state images
// =====================================================================================================================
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

// Init shadow DS from real DS — call BEFORE sub_11080 to capture pre-init state
void v2_vm_init_shadow_early(uint16_t ds_val);
// Run v2 init chain (sub_11080 equivalent) on shadow DS
void v2_vm_run_init(uint16_t ds_val);
// A DATA.DAT chunk read without the loader's DS / FS effects on the game: the MT-32 world (v2_mt32.cpp) reads its
// driver, bank, SFX set and tracks so.
extern "C" uint32_t v2_chunk_read_private(uint16_t cid, uint8_t* dest, uint32_t max_size);
// Glyph cell data: the language bank's page for its codes, ds:0x687D + idx * 72 otherwise.
const uint8_t* v2_glyph_bytes(const uint8_t* s, uint16_t glyph_index);

// UX stage 6 phase 2: a text item of a CJK language bank — a box's UTF-8 text
// (or a raw YES/NO word) that v2_draw_ui paints with the bank's Unifont 16x16
// glyphs over the cells loc_124c5 filled with spaces. Lives while its first
// cell still holds that space (the box close / sub_12816 zero the cells).
struct V2TextItem { uint8_t on, raw; uint16_t col, row; char utf8[400]; };
extern V2TextItem v2_text_items[8];
const uint8_t* v2_lang_wide_glyph(uint32_t cp, uint8_t* w);   // 16 rows u16 LE, bit 15 = left; null = none

// =====================================================================================================================
// The frame loop
// =====================================================================================================================
// V2 game loop — runs in separate thread, synchronized with original via barriers.
// Each phase runs in parallel with the original's corresponding phase.
// seg000 calls v2_signal_phase() at each eip to trigger the v2 phase + wait for completion.
enum V2Phase {
    V2_PHASE_FRAME_BEGIN = 0,  // level check + state init (eip 0x001E)
    V2_PHASE_PRE_VM,           // sub_12352..sub_1673c (eip 0x001E..0x0036)
    V2_PHASE_VM,               // sub_14207 (eip 0x0039)
    V2_PHASE_POST_VM,          // sub_1386b..sub_1064b (eip 0x003C..0x004E)
    V2_PHASE_RENDER1,          // render + rotation1 + pageflip1 (eip 0x0051..0x0071)
    V2_PHASE_POST_FLIP1,       // sub_12e16..sub_12d2c (eip 0x0074..0x0083)
    V2_PHASE_RENDER2,          // rotation2 + pageflip2 (eip 0x0086..0x00A6)
    V2_PHASE_POST_FLIP2,       // sub_10753..sub_101be (eip 0x00A9..0x00B8)
    V2_PHASE_RENDER3,          // rotation3 + pageflip3 (eip 0x00BB..0x00D8)
    V2_PHASE_AUDIO_TICK,       // word_30C14=0 + sub_108c8 (eip 0x00DB..0x00E1) —
                               // №59: signaled BEFORE sub_1086f so the 108c8
                               // mirror runs in orig order (it used to ride
                               // POST_FLIP3, i.e. after the 1086f flip+vsync)
    V2_PHASE_POST_FLIP3,       // sub_10350 + sub_1086f epilogue (eip 0x00E4..0x00E7)
    V2_PHASE_FRAME_END,        // verify + cleanup

    // === Blocking phases (signaled around orig blocking loops) ===
    // Each maps 1:1 to specific v2 mirror function. orig signals BEFORE entering
    // its blocking loop, v2 dispatcher invokes corresponding mirror which has
    // the FULL blocking loop logic. Both threads spin reading input in parallel,
    // both exit when input matches. v2_render_buf shows v2's render (with palette
    // anim, dialog text, etc). In V2_ONLY same mirror functions called inline.
    V2_PHASE_VIKING_SWITCH_LOOP,  // sub_10138 loc_10169 — viking switch screen
    V2_PHASE_PAUSE_ENTRY,         // sub_11ba5 BEFORE loc_11c1f (eip 0x1bbd..0x1c1c) —
                                  // sets word_28925=0x11, word_28927=1 (mode=carrying),
                                  // sprite mode 2, cursor pos, sub_11f47 proximity.
                                  // Without it, v2 starts pause loop in mode 0 while
                                  // orig is in mode 1 → diverging item handler paths.
    V2_PHASE_PAUSE_LOOP,          // sub_11ba5 loc_11c1f — TAB pause
    V2_PHASE_TRANSITION_TEXT,     // sub_104A1 loc_104C3 — quit-prompt iter body
    V2_PHASE_PASSWORD_PROMPT,     // sub_1041c — password input
    V2_PHASE_PRE_SUB_1086F,       // BEFORE orig sub_1086f at eip 0xE7 — v2 mirror
                                  // processes shadow cmd buffer first so orig's
                                  // m2c v2_draw_ui inside sub_1086f reads fresh
                                  // shadow glyph buffer (dialog text).
    V2_PHASE_PW_ENTRY,            // orig signals at sub_104A1 entry (line 2706)
                                  // BEFORE pre-loop setup (sub_1450b/sub_1047c
                                  // prelude, palette OUTs). v2 runs equivalent
                                  // shadow setup so loop iters start aligned.
    V2_PHASE_PW_EXIT,             // orig signals at sub_104A1 loc_104FF (line 2748)
                                  // AFTER loop exit + post-loop sub_12352 + word_28814
                                  // toggle. v2 runs equivalent shadow cleanup
                                  // (sub_165aa/sub_1DD9C/sub_1C8F1/sub_1E0C7/sub_16775
                                  // pair + sub_12816 glyph clear).
    V2_PHASE_INPUT_UPDATE,        // orig signals from INSIDE sub_12352 (after ax is
                                  // computed and v2_input_snapshot written, before
                                  // word_28896/28898/2889A get set). v2 handler runs
                                  // v2_read_input_12352_iter ONCE per orig sub_12352 call,
                                  // so shadow input state tracks orig 1:1 across all
                                  // call sites (main loop + sub_1086f recursion +
                                  // VIKING_SWITCH/TRANSITION_TEXT/PAUSE_LOOP iters).
                                  // Without this signal, orig calls sub_12352 multiple
                                  // times per frame (sub_1086f recursion etc.) but v2
                                  // only mirrors at PRE_VM → shadow_28896/2889A lag,
                                  // PSNAP-DIVERGE at 0x03B6/0x03B8/0x03BA.
};
void v2_signal_phase(V2Phase phase, uint16_t ds_val);  // signal v2 thread + wait
void v2_game_thread_start();   // launch v2 thread (called once at startup)
void v2_game_thread_stop();    // stop v2 thread
void v2_run_animation_vm(uint16_t ds_val);  // legacy: full frame (used during init)

// The render thread's tick counter — bumped by render.cpp's render thread after each (orig + v2) render_callback pair;
// v2_phase_post_vm waits for one tick so the palette flag is cleared before the trace compare.
extern std::atomic<uint64_t> v2_render_tick;
extern std::condition_variable v2_render_tick_cv;
extern std::mutex v2_render_tick_mutex;

// The game-frame counter: bumped at the FRAME_BEGIN barrier — the one sync point the original and the mirror cross
// together — and once per iteration of a blocking loop (v2_blocking_loop_tick). The replays' frame coordinate.
extern int v2_dbg_pre_vm_iter;
extern int v2_dbg_post_vm_iter;   // its pair for the diagnostics: bumped at the post-VM phase's entry
// (#32) The deterministic render-frame index: one per game frame, not inflated by the blocking loops.
extern int v2_render_frame;

// The world generation (v2_vm.cpp): bumped on the game thread wherever the world is rebuilt
// wholesale — the level load (the sub_11080 mirror, right after the fade-out of the old world:
// a transition, a death restart of the same level number, the password / debug / START_LEVEL
// jumps), a state image (debug LOAD, the lockstep's images), a rewind step — and carried by
// every snapshot. The presenter's history across flips holds within one generation only: two
// flips of different generations are no sub-frame pair, a frame's camera end is no predecessor
// of a frame of another generation, the presentation camera and the object motion history
// start over. (2026-10-07: the level load runs inside PRE_VM and the loop returns to the VM of
// the same frame, so the new level's first sub-frames carried the frame counter of the old
// screen's last frame + 1 — the exact logical camera was the line from the old camera to the
// new one, and the picture jumped and slid back at every level start.)
extern uint32_t v2_world_gen;
// The engine's side of MOTION EXACT (v2_smooth.h):
int v2_flip_subframe(void);                        // v2_vm.cpp: 1..3 inside render1..3, else 0 (the game thread, at the flip)
int16_t v2_subsprite_delta_fn(int type, int16_t d); // v2_vm.cpp: the catch-up step of render1 / 2 / 3 (type 0 / 1 / 2) for a whole step d

// =====================================================================================================================
// The input
// =====================================================================================================================
extern uint16_t v2_input_snapshot;   // input_keys as the original's sub_12352 took it (test mode: seg000 stores it for the mirror's read)
// The render thread writes word_30bbe (ds:0x86DE) directly — the DOS INT 9 ISR's semantics: an atomic OR / AND-NOT of
// the shadow word, with every stored phase snapshot patched in lockstep.
extern "C" void v2_shadow_input_or(uint16_t bit);
extern "C" void v2_shadow_input_and_not(uint16_t bit);
// The shadow word_288AC (the intro mode flag), read by the render thread's KEYDOWN handler for the mirror of the
// INT 9 ISR's intro dispatch (eip 0x6458).
extern "C" uint16_t v2_shadow_word_288ac();
// (task #37) The INT 9 letter channel on the shadow: the character of a DOS scan code through the original's own
// table in DS, into [28C].
extern "C" void v2_mirror_int9_char(uint8_t dos_scan);
// The SDL replacement for the orig int 9 ISR's effect on word_30bbe in INTRO mode (word_288ac == 0x8000: a non-spec
// key sets the word to 0xFFFF, the any-key edge; movement keys do not leak into the game) — applied to the OR'd ax
// at the read point, by the original's sub_12352 (test mode) and by the mirror's read (game build).
uint16_t v2_input_intro_mask(uint16_t prev_ax_or, uint16_t word_288ac, uint16_t input);
// The mirror of the spec-key OR-ins of the original's sub_10350 on the shadow, synchronously on the game thread
// BEFORE the original's F10 detection runs (the prompt's entry signal inside the same frame reads them).
extern "C" void v2_spec_ors_mirror_10350();
// (#61) bridge getter: the real-world AIL instance needs the m2c DS paragraph.
extern "C" uint16_t v2_ail_get_real_ds(void);

// =====================================================================================================================
// The view of the loaded level
// =====================================================================================================================
extern int v2_view_w;             // v2_vm.cpp: the loaded level's view width (0x140, or the WIDE option's, clamped to the map)
// WIDE (2026-10-07): the columns of the erase passes' window. The original's sub_1DE05 pass 2,
// sub_1C8F1 and sub_1DF6A part 2 walk the 0x2B columns of the VGA page from the camera's scroll
// column — the 344 px the page holds (320 shown, a pel pan, two cells of slack). A wide view
// shows cells beyond them (the wing past 344 px), where nothing was ever restored: the page lists
// keep a record there until its slot's next one (v2_page_list_bake's wing rule), so the image of
// an object removed in the wing — an item picked up, an arrow, a dying enemy at the right edge of
// the view — stayed until the camera moved (level 5 at 426 px: the items at x = 338 / 346 with the
// camera at 0 kept their records on two pages after the pickup, their slots inactive). The three scans and the
// bake's window take the view's columns: 0x2B plus the wing's cells (51 at 384, 57 at 426); the
// VGA byte copies stay within the page's 0x56 bytes per row (a wing cell has no VGA address), the
// page-list copies take the whole span. At 320 this is 0x2B, every path byte for byte the original.
static inline int v2_erase_cols(void) { return 0x2B + (v2_view_w > 0x140 ? (v2_view_w - 0x140 + 7) >> 3 : 0); }
extern "C" int v2_view_rows(void);           // v2_vm.cpp: 176 / 200 (LVX scene) / 224 (LVX_TALL224 level)
// The rows of the erase passes' window (the pair of v2_erase_cols above): the page's 0x19 rows,
// 0x1E on an LVX_TALL224 level — what sub_1C8F1's mirror, the compositor's page-word window and
// the bake already took; sub_1DE05 pass 2 and sub_1DF6A part 2 scanned 0x19 there until
// 2026-10-07, so a sprite in the rows below 200 px of the console finale (the crowd at y = 192)
// was never erased and left a record per animation frame behind (4 per slot at frame 1400).
static inline int v2_erase_rows(void) { return v2_view_rows() == 224 ? 0x1E : 0x19; }
// UX stage 9: the view height of the loaded level in px — 0xB0 (176, the orig VGA split) on every canonical level,
// 224 on an LVX_TALL224 variant. Set by v2_load_template; read by sub_113b0 / 113d8's mirrors and the sprite culling.
extern int v2_view_h_cur;

// UX stage 2: the SNES parallax layer (display lane only — never touches DS,
// the shadow VGA or the canon replays). Loaded per level from the head copy
// in DS (0x25EC map chunk, 0x25EE tile chunk, 0x25F2/0x25F4 = fx/fy), see
// tools/assets/parallax_snes.py for the chunk formats and the measured model:
//   par = (cam * f) >> 8 per axis (8.8), bit 15 = autoscroll at f/256 px per
//   console frame — kept time-true at the 70 Hz tick: acc += f*6 per tick,
//   px = acc / 1792 (= f/256 * 60/70).
struct V2ParallaxLayer {
    bool     on;        // level has a layer and V2_PARALLAX != 0
    uint16_t w, h;      // map size in 8x8 tiles
    uint16_t fx, fy;    // head +0x3F / +0x41
    uint32_t acc_x, acc_y;   // autoscroll accumulators, units of 1/1792 px
    uint32_t off_x, off_y;   // phase offsets in px: optional map trailer [off_x u16][off_y u16]
                             // after the cells (the Genesis scenes' self-driven plane B starts at
                             // the console's own phase; 0 when the trailer is absent)
    uint32_t ntiles;
    const uint8_t*  tiles;   // ntiles x 64 pixels (nibbles, 0 = transparent)
    const uint16_t* map;     // w*h cells: idx | pal<<10 | prio<<13 | hf<<14 | vf<<15
};
extern V2ParallaxLayer v2_parallax;
// The LVX trailer (extra level slots, scenes and their flags; v2_lvx.h): the parser of a loaded exe_static image,
// the flags of a slot (0 = a canonical slot / no trailer), and whether the slot in the game state (ds:0x25AD) is an
// LVX full-screen scene.
extern "C" void v2_lvx_load(const uint8_t* img, uint32_t size);
extern "C" uint16_t v2_lvx_flags(uint16_t level);
extern "C" int v2_scene_fullscreen(void);

// =====================================================================================================================
// The state image and the exit
// =====================================================================================================================
// (direction V step 2) A full state snapshot of the world to / from a file; 0 = done.
extern "C" int v2_state_save(const char* path);
extern "C" int v2_state_load(const char* path);
// A fatal exit raised by the game thread (sub_10dba's mirror) shows its console text in a message box: v2_main.cpp
// calls this after the presenter loop, on the thread a message box belongs to (v2_main.cpp sets the id at its start).
void v2_fatal_box_at_exit(void);
extern SDL_threadID v2_main_thread_id;
