// host.cpp — the engine's questions to the process (engine/host.h), answered by the process's devices.
#include <atomic>
#include <cstdint>
#include <SDL2/SDL.h>
#include "engine/host.h"
#include "app/ui_service.h"
#include "engine/ds_hash.h"
#include "engine/engine.h"
#include "engine/input.h"
#include "headless/headless_main.h"
#include "presenter.h"
#include "render.h"
#include "v2_gamestate.h"
#include "v2_input_recorder.h"
#include "v2_main.h"
#include "v2_net.h"   // UX stage 8 step 3: the per-frame hash of the lockstep
#include "v2_render_funcs.h"
#include "v2_timing.h"

// ---------------------------------------------------------------------------------------------------------------------
// The keyboard
// ---------------------------------------------------------------------------------------------------------------------
// SDL spec-key snapshot — covers V2_ONLY where seg000 sub_12352 doesn't run.
// In test mode seg000 also takes snapshot at sub_12352 line 5623; both
// paths update the same buffer so worst case it's refreshed twice/frame.
void v2_host_keys_latch(GameState& g) {
    (void)g;
    sdl_spec_snapshot_take();
}

uint8_t v2_host_key(GameState& g, uint16_t spec_off) {
    (void)g;
    return sdl_spec_get(spec_off);
}

uint8_t v2_host_key_now(GameState& g, uint16_t spec_off) {
    (void)g;
    return sdl_spec_state_get(spec_off);
}

void v2_host_key_consumed(GameState& g, uint16_t spec_off) {
    (void)g;
    sdl_spec_consumed(spec_off);
}

// Seq channel: in V2_ONLY the mirror of sub_12352 IS the world's only 12352 read —
// count it and drain/inject recorder events here, before the exchange
// (test mode does this in orig sub_12352; doing it in both would
// double-count). Also fixes V2_ONLY recording, which previously had
// no drain site at all (pending events flushed only at shutdown).
uint16_t v2_host_presses(GameState& g) {
    (void)g;
    v2_input_tick_12352();
    const uint16_t new_kd = sdl_input_press_edges.exchange(0, std::memory_order_relaxed);
    g_last_sub12352_new_keydowns = new_kd;
    return new_kd;
}

// NOTE: input_keys is held-state tracker (KEYDOWN ORs, KEYUP clears).
uint16_t v2_host_keys_held(GameState& g) {
    (void)g;
    return input_keys;
}

// Mirror orig sub_11080 word_30bbe clear (eip 0x10E5) on input_keys/input_keys_v2.
// These are m2c port SDL adapter held-state trackers — not present in orig DOS,
// but used by v2_input_intro_mask. Without this sync, held key across level
// transition leaks into v2_read_input_12352_iter via input_keys → dialog cmd 4 wait
// sees ax=0x8000 → edge fires on first iter → dialog auto-dismiss.
void v2_host_keys_clear(GameState& g) {
    (void)g;
    input_keys.store(0, std::memory_order_relaxed);
    input_keys_v2.store(0, std::memory_order_relaxed);
}

// №52: replay events must keep flowing INSIDE blocking loops too. The replay-determinism change
// moved the drain onto sdl_spec_snapshot_take (FRAME_BEGIN) — but a
// blocking loop never reaches FRAME_BEGIN, so due events piled up
// undrained, input_keys stayed frozen and BOTH sides (orig per-iter
// 12352 reads the same input_keys global) waited until max-frames.
// Every scenario whose replay tail crossed such a loop "passed" in
// silence (no compares ran past the freeze). Same game thread as the
// snapshot drain — the race-free invariant holds.
// V2_DRAIN_LOG tags the events this tick delivers "loop" (v2_input_recorder.cpp): a
// recording made by the game build before the read-then-tick order of these loops
// lands such an event one iteration later now — the tag tells which ones to move.
void v2_host_loop_keys(GameState& g, const char* site) {
    (void)g;
    v2_replay_drain_in_loop = true; v2_replay_drain_site = site;
    v2_replay_drain_to_state();
    v2_replay_drain_in_loop = false; v2_replay_drain_site = nullptr;
}

// ---------------------------------------------------------------------------------------------------------------------
// The display
// ---------------------------------------------------------------------------------------------------------------------
void v2_host_retrace_wait(GameState& g) {
    (void)g;
#if defined(V2_ONLY) && !defined(HEADLESS)
    v2_tick_sleep();              // stage 6.3: single pacing source (v2_timing.h)
#elif defined(HEADLESS)
    // headless: no display → spin without pacing (the loop itself
    // generates the ticks). Tiny yield keeps the box responsive.
    SDL_Delay(0);
#else
    SDL_Delay(4);                 // test mode: faster verify
#endif
}

void v2_host_loop_wait(GameState& g) {
    (void)g;
    v2_tick_sleep();  // stage 6.3: single pacing source
}

void v2_host_delay(GameState& g, uint32_t ms) {
    (void)g;
    SDL_Delay(ms);
}

// CRTC pixel pan mirror — update v2 render buffer offset.
// orig writes to VGA hardware via OUT(0x3C0); m2c port mirrors via
// myDrawInfo->myPixelOffset. v2 mirrors via myDrawInfo_v2->myPixelOffset
// so v2 render output also reflects pan adjustment.
void v2_host_pixel_pan(GameState& g, uint8_t pan) {
    (void)g;
    if (myDrawInfo_v2) myDrawInfo_v2->myPixelOffset = pan / 2;
}

// Publish the DAC to the presenter on every dispatch tick — the DOS
// DAC legitimately changes mid-frame (red full-upload phase vs slot-0
// burst phase on the level-2 lift); one-snap-per-frame publishing turned
// that into hard 35 Hz flicker. See v2_publish_dac_palette (v2_render_funcs.cpp).
void v2_host_dac(GameState& g) {
    (void)g;
    v2_publish_dac_palette();
}

// ---------------------------------------------------------------------------------------------------------------------
// The process
// ---------------------------------------------------------------------------------------------------------------------
void v2_host_service(GameState& g) {
    v2_ui_service(g);                  // UX stage 3: menu pause / options / debug tools
}

void v2_host_frame_limit(GameState& g) {
#ifdef HEADLESS
    // HEADLESS: enforce --max-frames timeout. Exit cleanly when reached.
    (void)g;
    headless_check_exit();
#elif defined(V2_ONLY)
    // The windowed game build stops at the same point as the headless builds — after the
    // third flip of frame N, or inside a blocking loop's iteration — instead of wherever the presenter thread's
    // check happened to catch the game thread (0..6 publishes of jitter in the tail of a replay).
    if (g_v2only_max_frames > 0 && g.eng.game_frame >= g_v2only_max_frames) v2_only_clean_exit("max-frames");
#else
    (void)g;
#endif
}

// UX stage 8 step 3: the lockstep's proof — every client hashes its DS at
// the same point of the same frame; the host compares (V2-NET-DESYNC).
void v2_host_frame_hash(GameState& g) {
    if (v2_net_active() && v2_net_synced()) {
        static uint8_t held[0x10000];
        v2_net_send_hash(g.eng.game_frame, v2_ds_hash(v2_game_segment(held)));
    }
}
