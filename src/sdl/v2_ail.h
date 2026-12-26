// v2_ail.h — what v2_ail.cpp gives the other modules: the bridge between the game's sound calls and the AIL
// driver (the interpreted blob or its native port). Every entry point mirrors one tail of the original's sound
// functions; g = the state of the world the call belongs to.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState

// The gate: 1 everywhere but in the unit world (the function tests' synthetic DS holds garbage segment words and
// must never boot the driver).
int v2_ail_native_on();
// The unit-world marker: set by v2_fn_test.cpp (absent in V2_ONLY builds).
extern int v2_fntest_running;

// boot — the exact sub_17561 tail over the driver; 1 once a world's driver is up
int v2_ail_boot(GameState& g, uint8_t* snd, uint32_t snd_size, uint16_t ds_val, uint32_t blob_size, uint32_t bank_size);
int v2_ail_booted();

// music / sequence start — the exact sub_176bd tail. si selects the slot family: 0 = music, 2/4/6/8 = the SFX
// slots. Returns the driver handle (0xFFFF on failure).
uint16_t v2_ail_seq_start(GameState& g, uint8_t* snd, uint32_t snd_size, uint16_t ds_val, uint16_t bx_seg, uint16_t ax_seq, uint16_t si);
// per-slot stop — the sub_17912 body for one slot: fnAB stop, fn98 release, the slot words cleared
void v2_ail_seq_stop_slot(GameState& g, uint16_t si);
// music fade — sub_178f1: fnB1 on the music handle, down to 0 over 1000 ms
void v2_ail_music_fade(GameState& g);
// music mute-stop — sub_108c8 loc_10959: fnAB stop + fn98 release on the music handle, the DS slot words kept
void v2_ail_music_mute_stop(GameState& g);
// SFX start — the exact sub_177bb tail (the slot scan si = 8..2); the handle, 0xFFFF when muted or no slot is free
uint16_t v2_ail_sfx_play(GameState& g, uint8_t* snd, uint32_t snd_size, uint16_t ds_val, uint16_t ax_seq);
// SFX stop by sequence — the shared slot-scan body of sub_1782a / sub_1787f
void v2_ail_sfx_stop_seq(GameState& g, uint16_t ax_seq);
// MUSIC VOL / SFX VOL (2026-09-11, the game build only): fnB1(handle, pct, 0), the sequence volume set at once
void v2_ail_seq_set_volume(GameState& g, uint16_t handle, uint16_t pct);

// the timer tick — one fn67 of the driver, on every live instance under one lock
void v2_ail_tick();
// what the AIL timer callback returns (the PIT divisor snapshot): the MT-32 instance's timer callback
uint16_t v2_ail_pit_cb_value(void);

// The audible sink of the test build, on the audio thread: drain the bridged calls and tick it up to the
// sample position `pos`
void v2_ail_sink_pump(uint64_t pos);

// The REAL-world instance of the test build, fed by the sub_1bec2 bridge of seg002: the ORIGINAL m2c code runs every
// AIL chain and only the jump INTO the blob is redirected here. The gate (0 in the game build: no m2c world), the
// call of the handler the original's lookup resolved, with the caller's stack words (returns ax), and dx of that call.
int v2_ail_orig_enabled();
uint16_t v2_ail_orig_bridge(uint16_t handler_off, const uint16_t* args, int argc);
uint16_t v2_ail_orig_last_dx();

// FRAME_BEGIN barrier verify of the test build: AIL call parity + OPL stream parity of the two worlds
void v2_ail_parity_verify(int frame);

// the timbre cache the driver was handed — a block of the state image ("AILC")
uint8_t* v2_ail_cache_data(uint32_t* size);
