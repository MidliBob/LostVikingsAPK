// input.h — what input.cpp gives the other files: the input words: the read of sub_12352, the keyboard's mirror on
// the shadow DS, the demo input.
#pragma once
#include <cstdint>
#include "v2_gamestate.h"   // GameState

extern uint16_t v2_input_snapshot;   // input_keys as the original's sub_12352 took it (test mode: seg000 stores it for the mirror's read)
// The render thread writes word_30bbe (ds:0x86DE) directly — the DOS INT 9 ISR's semantics: an atomic OR / AND-NOT of
// the shadow word, with every stored phase snapshot patched in lockstep.
void v2_shadow_input_or(uint16_t bit);
void v2_shadow_input_and_not(uint16_t bit);
// The shadow word_288AC (the intro mode flag), read by the render thread's KEYDOWN handler for the mirror of the
// INT 9 ISR's intro dispatch (eip 0x6458).
uint16_t v2_shadow_word_288ac();
// The INT 9 letter channel on the shadow: the character of a DOS scan code through the original's own
// table in DS, into [28C].
void v2_mirror_int9_char(uint8_t dos_scan);
// The SDL replacement for the orig int 9 ISR's effect on word_30bbe in INTRO mode (word_288ac == 0x8000: a non-spec
// key sets the word to 0xFFFF, the any-key edge; movement keys do not leak into the game) — applied to the OR'd ax
// at the read point, by the original's sub_12352 (test mode) and by the mirror's read (game build).
uint16_t v2_input_intro_mask(uint16_t prev_ax_or, uint16_t word_288ac, uint16_t input);
// The mirror of the spec-key OR-ins of the original's sub_10350 on the shadow, synchronously on the game thread
// BEFORE the original's F10 detection runs (the prompt's entry signal inside the same frame reads them).
void v2_spec_ors_mirror_10350();

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
uint16_t v2_input_or(GameState& g, uint16_t ax_prev);
void v2_input_clear_12345(GameState& g);   // sub_12345 (eips 0x2345..0x2351): input state clear.
void v2_read_input_12352_iter(GameState& g);   // Helper: replicate orig sub_12352 input read into shadow DS.
void v2_demo_input_12d72(GameState& g);   // sub_12d72: demo input record/replay tick.

// The same for a caller that still holds the DS as a pointer; they go when those callers take a GameState.
inline uint16_t v2_input_or(uint8_t* s, uint16_t ax_prev) { GameState g{s}; return v2_input_or(g, ax_prev); }
inline void v2_input_clear_12345(uint8_t* s)     { GameState g{s}; v2_input_clear_12345(g); }
inline void v2_read_input_12352_iter(uint8_t* s) { GameState g{s}; v2_read_input_12352_iter(g); }
inline void v2_demo_input_12d72(uint8_t* s)      { GameState g{s}; v2_demo_input_12d72(g); }
