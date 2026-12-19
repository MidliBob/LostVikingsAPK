// sfx_audit.h — what sfx_audit.cpp gives the other files: the SFX audit of test mode: every effect start of the
// original against the mirror's.
#pragma once
#include <cstdint>

// The SFX audit: an event into the audit ring (source 0 = the original, 1 = the mirror) and the final dump at exit.
void v2_audit_log_sfx(uint8_t source, uint16_t seq, uint16_t obj);
void v2_audit_dump_final();

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
uint16_t v2_audit_compute_handle(uint16_t seq, uint16_t obj, int frame, int fire_idx);
void v2_audit_reset_fire_counters();
int v2_audit_v2_next_fire_idx(uint16_t obj);
void v2_audit_check_frame_end();
void v2_audit_periodic();
