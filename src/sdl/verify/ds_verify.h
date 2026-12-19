// ds_verify.h — what ds_verify.cpp gives the other files: the DS and segment comparisons of test mode, and the skip
// set they share.
#pragma once
#include <cstdint>

// Post-init verification: compare all segments after init, before game loop
void v2_vm_verify_after_init(uint16_t ds_val);
// Post-game-loop verification
void v2_vm_verify_game_loop(uint16_t ds_val);
void v2_vm_verify_tilemap(uint16_t ds_val);
void v2_vm_verify_all_segments(uint16_t ds_val);
bool v2_ds_verify_skip(uint32_t i);   // the verify skip set, byte-granular (the V2_DSHASH=2 diagnostic of v2_render_funcs.cpp asks it)

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
bool v2_ds_hash_skip(uint32_t i);
void v2_verify_audio_slots_symmetry(uint8_t* real_ds, uint8_t* shadow_ds, int frame);
void v2_vm_verify_collision(uint8_t* shadow);
void v2_vm_verify_subsprites(uint16_t ds_val);
void v2_vm_verify_fs(uint16_t ds_val);
void v2_vm_verify_object_consistency(uint8_t* shadow);
void v2_vm_verify_page_state(uint8_t* shadow);
void v2_vm_verify_object_refs(uint8_t* shadow);
extern int v2_phase_verify_frame;
void v2_phase_verify(const char* phase);
void v2_frame_end_verify();
uint32_t v2_es_hash(uint8_t* ds, uint16_t obj_idx);
uint32_t v2_fs_hash(uint8_t* ds);
uint32_t v2_fs_hash_shadow();
