// probes.h — what probes.cpp gives the other files: debug probes: the write ring, the hardware watchpoint, the flip
// ring, the object trace.
#pragma once
#include <cstdint>
#include "engine/memory.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"

// The per-address write ring of the instrumented diagnostic addresses, and the command-queue log's entry of the
// original's side (the ADD word_2A66F sites).
void v2_log_write_ring(uint16_t addr, uint16_t old_val, uint16_t new_val, bool is_shadow, const char* src);
void v2_cmdq_log_orig(int cmd, uint16_t wr_before, int step);

// (Task #21) the ring of one object's draw decisions on both sides — the traced object's index (env
// V2_OBJTRACE_DI; 0xFFFF = off) and a record.
extern int v2_objtrace_di;
void v2_objtrace(const char* tag, int a, int b, int c, int d);
// (#32) the flip ring's dump at exit: page flips and sub_10130 entries.
void v2_flipring_dump(void);
// The hardware watchpoint of the writer hunts (Linux; no-ops elsewhere): arm it on a byte, drain its samples.
void v2_hw_wp_arm(uint8_t* ptr, const char* label);
void v2_hw_wp_drain();

// Task #21 ring: per-sub-frame trace of one object's draw decisions on BOTH
// sides. Writers: orig sub_1dd9c head (gate path), orig type-2 renderer entry,
// v2 draw_sprites layers. Dumped on the first hard events (event-based).
struct V2ObjTrace { uint32_t seq; char tag[12]; int16_t a, b, c, d; };
// Helper macros: instrument byte writes to ds:0x91A4
#define V2_WRITE_91A4_SHAD(val, src) do { \
    uint8_t _v = (val); \
    v2_log_write_ring(DS_KEY_ALT, v2gs(v2_vm_shadow_ds).key_alt_b(), _v, true, src); \
    v2gs(v2_vm_shadow_ds).key_alt_b(_v); \
} while(0)

// ---------------------------------------------------------------------------------------------------------------------
// Between the engine's files
// ---------------------------------------------------------------------------------------------------------------------
extern V2ObjTrace v2_objtrace_ring[256];
extern uint32_t v2_objtrace_n;
void v2_pixwatch_stage(const char* stage);
void v2_trace_object_env_init();
void v2_dump_write_ring(const char* reason);
void v2_chunk_trace_note(char kind, uint16_t chunk_id, const uint8_t* dest, uint32_t size, void* ra);
void v2_pl_trace_ds(const char* where, const uint8_t* s, int slot);
void v2_content_miss_report(const char* kind, uint8_t* s, uint16_t cls, uint16_t chunk, uint16_t spawn_idx);
void v2_flipring_push(uint8_t tag, uint16_t frame, uint16_t a39c, uint16_t lv, void* caller);
void v2_content_sweep_tick(uint8_t* s);
bool v2_dbg_dump_frame_ppm(const char* fn);
void v2_hw_wp_arm_ds(uint16_t offset);
