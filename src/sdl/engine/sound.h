// sound.h — what sound.cpp gives the other files: the game's sound calls: music and effects through the AIL bridge.
#pragma once
#include <cstdint>
#include <map>
#include "v2_gamestate.h"   // GameState

// Bridge getter: the real-world AIL instance needs the m2c DS paragraph.
uint16_t v2_ail_get_real_ds(void);

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
extern thread_local bool v2_in_replay_anim;
extern std::map<uint16_t, uint32_t> v2_chunk_sizes_by_seg;
// orig sub_178d6 (vikings.exe_seg000.cpp:16062): if music not muted, replay it.
void v2_music_start_178d6_v2(GameState& g);
void v2_audio_tick_108c8(GameState& g);   // sub_108c8 (seg000): Sound state toggle + cleanup.
void v2_ail_init_17561(GameState& g);   // sub_17561: AIL sound driver init.
void v2_music_dispatch(GameState& g, uint16_t type_byte_offset);
namespace fx {
int play_sfx(GameState& g, uint16_t seq, uint16_t obj);
void play_sfx_no_audit(GameState& g, uint16_t seq);
void play_music(GameState& g, uint16_t bx_seg);
void stop_all_sfx(GameState& g);
}

// The same for a caller that still holds the DS as a pointer (the engine's files not moved yet, the script VM);
// they go when those callers take a GameState.
inline void v2_music_start_178d6_v2(uint8_t* s) { GameState g{s}; v2_music_start_178d6_v2(g); }
inline void v2_audio_tick_108c8(uint8_t* s)     { GameState g{s}; v2_audio_tick_108c8(g); }
inline void v2_ail_init_17561(uint8_t* s)       { GameState g{s}; v2_ail_init_17561(g); }
inline void v2_music_dispatch(uint8_t* s, uint16_t type_byte_offset) { GameState g{s}; v2_music_dispatch(g, type_byte_offset); }
namespace fx {
inline int  play_sfx(uint8_t* s, uint16_t seq, uint16_t obj) { GameState g{s}; return play_sfx(g, seq, obj); }
inline void play_sfx_no_audit(uint8_t* s, uint16_t seq)      { GameState g{s}; play_sfx_no_audit(g, seq); }
inline void stop_all_sfx(uint8_t* s)                         { GameState g{s}; stop_all_sfx(g); }
}
