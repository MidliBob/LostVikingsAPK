// objects.h — what objects.cpp gives the other files: the objects: slots and sub-sprites, spawning and despawning,
// the per-frame movement, ground snap and collision resolution.
#pragma once
#include <cstdint>

// The engine's side of MOTION EXACT (v2_smooth.h): the catch-up step of render1 / 2 / 3 (type 0 / 1 / 2) for a whole
// step d.
int16_t v2_subsprite_delta_fn(int type, int16_t d);

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
void v2_spawn_table_13ba5(uint8_t* s);
void v2_despawn_bounds_13c0c(uint8_t* s);   // sub_13c0c: set viewport despawn bounds + mark out-of-bounds objects.
// sub_13ae0 (seg000 eips 0x3ae0..0x3ba4): spawn one visible spawn-table entry.
bool v2_spawn_visible_entry_13ae0(uint8_t* s, uint16_t si_idx, uint16_t di_off);
void v2_spawn_bounds_scan_13a94(uint8_t* s);   // loc_13a94: clamp bounds + spawn loop (per-entry body = sub_13ae0).
void v2_spawn_visible_13a0e(uint8_t* s);   // sub_13a0e: initial viewport scan — called from sub_11080 level init.
void v2_spawn_vikings_11569(uint8_t* s, uint16_t di_table);
uint16_t v2_spawn_table_end_11383(uint8_t* s);   // sub_11383: find end of spawn table.
bool v2_spawn_gate_13d30(uint8_t* s, uint16_t di_spawn);
int32_t v2_spawn_slot_13d52(uint8_t* s);   // sub_13d52 (seg000 eips 0x3D52..0x3D67): first free slot in 0..0x28.
void v2_subsprite_walk_12fc6(uint8_t* s);
void v2_subsprite_walk_12fcb(uint8_t* s);
void v2_subsprite_walk_12fd0(uint8_t* s);
void v2_clear_velocities_15517(uint8_t* ds);   // sub_15517 (eip 0x5517-0x552F): clear X/Y velocity for all objects.
void v2_apply_velocity_1386b(uint8_t* shadow);
void v2_ground_snap_1625d(uint8_t* shadow);
void v2_collision_resolve_13916(uint8_t* shadow);
void v2_anim_queue_1406d(uint8_t* shadow);
