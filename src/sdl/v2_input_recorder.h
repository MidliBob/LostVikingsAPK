#pragma once
#include <SDL2/SDL.h>

// V2_ONLY input record/replay. Drop-in wrapper for SDL_PollEvent.
//
// - Record mode (--record-input=<file>): keyboard events from SDL_PollEvent
//   are also logged to file with relative timestamps.
// - Replay mode (--replay-input=<file>): real keyboard events from SDL are
//   IGNORED entirely. Keyboard events come from the recorded file at the
//   recorded timestamps. Non-keyboard events (SDL_QUIT, SDL_WINDOWEVENT)
//   still flow through SDL_PollEvent so window can be closed normally.
// - Disabled mode (neither flag): pure SDL_PollEvent pass-through.
//
// File format (one event per line, frame-based for deterministic replay):
//   <frame_number> KD <ACTION>
//   <frame_number> KU <ACTION>
// frame_number = the engine's game_frame at event time. Replay injects event when
// current frame counter reaches that value → bit-by-bit reproducibility
// regardless of system clock / FPS variance.

// Initialize: pass record_file != NULL for record mode, replay_file != NULL
// for replay mode. Both NULL = pass-through. Mutually exclusive.
// strict_replay: in replay mode, after queue exhausted, behavior:
//   false (default): real keyboard takes over → user can continue interactively
//   true (--replay-strict): keep ignoring real keyboard forever (for headless/CI)
void v2_input_recorder_init(const char* record_file, const char* replay_file, int strict_replay);

// Drop-in replacement for SDL_PollEvent(&e). Returns 1 if event filled, 0 if
// no event pending. Behaviour depends on mode (see header comment).
int v2_input_poll_event(SDL_Event* e);

// UX stage 8 step 3 — the lockstep (v2_net.h). After the lobby: this client's
// events are captured instead of applied (the render loop hands its key events
// to v2_input_net_capture; a replay's events are captured when they fall due)
// and every read applies the batches of all players for that read.
void v2_input_recorder_net(int local_player, int synced);   // synced = 0: a joiner — free-running until the host's image lands at a main read
void v2_input_net_capture(const SDL_Event* e);
void v2_input_net_capture_bits(uint16_t bits, int down);   // this client's game controller: its bits as actions
// RECORD mode: a game controller's bits (player 0 = the first pad; `ACTION@k` for the pads of players 2..3)
void v2_input_record_bits(int player, uint16_t bits, int down);
// A keyboard event produced inside the process (the touch overlay): in RECORD mode it is logged
// the same way a live SDL keyboard event is; the lockstep capture stays with the caller.
void v2_input_record_synthetic_key(const SDL_Event* e);

// 2026-10-06: the KEYS 1/2/3 option (v2_ui.h viking_keys — the digits select a viking by the
// bits 0x1 / 0x2 / 0x4 of the input word). Whether it is on for THIS world: the game build
// takes the option, a replay its '# viking_keys N' header instead (the option can never change
// what a recording does; the canon has no header → off), the test build never. Every key bit
// entering the input words passes v2_input_bits_mask: with the option off the three bits are
// dropped, so the words hold exactly what the DOS keyboard table could put there.
int v2_viking_keys_on(void);
uint16_t v2_input_bits_mask(uint16_t bits);
// 0 = neither, 1 = recording, 2 = replaying (the menu locks the simulation options meanwhile:
// a recording's '# options' header is written once, at its start)
int v2_input_recorder_mode(void);

// RECORD mode only: flush pending key edges (captured by the render thread) to
// the file, tagged with the CURRENT game frame. Call from the game thread at the
// point input is read (sub_12352) so the recorded frame == the frame the game
// observes the input on — required for deadlock-free replay through blocking
// wait-loops that poll input without advancing the frame counter.
void v2_input_record_drain(void);

// Cleanup.
void v2_input_recorder_shutdown(void);

// Replay determinism: apply every replay event due by now on the calling (game) thread — at the snapshot of
// the spec keys, and (№52) inside the blocking loops.
int v2_replay_drain_to_state(void);
// Set by v2_blocking_loop_tick (engine/loop.cpp) around its drain, with the loop mirror doing the tick: V2_DRAIN_LOG tags
// the events such a drain delivers "loop".
extern bool v2_replay_drain_in_loop;
extern const char* v2_replay_drain_site;
// The sub_12352 call counter — the seq-delivery coordinate (and the lockstep's read coordinate) — and its tick at the
// single input-read point of the running world: a recording tags the pending events with it, a replay injects every
// event tagged up to it right before the read.
extern long g_sub12352_seq;
void v2_input_tick_12352(void);
