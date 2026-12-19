// sound.h — what sound.cpp gives the other files: the game's sound calls: music and effects through the AIL bridge.
#pragma once
#include <cstdint>
#include <map>

// (#61) bridge getter: the real-world AIL instance needs the m2c DS paragraph.
uint16_t v2_ail_get_real_ds(void);

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
extern thread_local bool v2_in_replay_anim;
extern std::map<uint16_t, uint32_t> v2_chunk_sizes_by_seg;
// orig sub_178d6 (vikings.exe_seg000.cpp:16062): if music not muted, replay it.
void v2_music_start_178d6_v2(uint8_t* s);
void v2_audio_tick_108c8(uint8_t* s);   // sub_108c8 (seg000): Sound state toggle + cleanup.
void v2_ail_init_17561(uint8_t* s);   // sub_17561: AIL sound driver init.
void v2_music_dispatch(uint8_t* s, uint16_t type_byte_offset);
namespace fx {
int play_sfx(uint8_t* shadow, uint16_t seq, uint16_t obj);
void play_sfx_no_audit(uint8_t* shadow, uint16_t seq);
void play_music(uint8_t* shadow, uint16_t bx_seg);
void stop_all_sfx(uint8_t* shadow);
}
