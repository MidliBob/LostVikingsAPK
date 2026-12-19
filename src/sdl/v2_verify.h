// v2_verify.h — the verification layer of v2_vm.cpp and the engine's debug probes. Test mode runs the original (the
// m2c translation) and the mirror side by side: the original's inline hooks report what it did, the mirror's phases
// compare at every barrier, and the first divergence is reported with its context. The game build compiles the
// layer too; nothing there calls the original's half of it.
#pragma once
#include <atomic>
#include <cstdint>

// =====================================================================================================================
// What the original's side reports — called from the hooks in src/vikings.exe_seg000.cpp and src/runtime/asm.cpp
// =====================================================================================================================
// A phase snapshot of the original's DS (PSNAP; phase_idx = V2PhaseSnapIdx of v2_vm.cpp): the mirror's shadow is
// compared with it at the same phase.
void v2_record_orig_phase_snap(int phase_idx);
// The original's DS hash after step idx of the post-VM chain (0: sub_1386b, 1: sub_1625d, 2: sub_15546, 3: sub_13916,
// 4: sub_1064b); the frame of these snapshots (bumped by the idx = 0 record, once per game frame).
void v2_record_orig_post_vm_hash(int idx);
extern int v2_orig_post_vm_frame;
// Right after the original's sub_115d2 completes: its exact DS for the mirror's comparison.
void v2_save_115d2_snapshot(uint8_t* orig_ds);
// The original's segments at three points of the level load (saved by seg000, compared by v2_load_level_data): FS
// after the chunk 3 decompress, the GS tile data after sub_11204, FS after sub_173c7.
extern uint8_t v2_orig_fs_after_chunk3[8192];
extern bool v2_orig_fs_after_chunk3_valid;
extern uint8_t v2_orig_gs_tiledata_snapshot[4096];
extern bool v2_orig_gs_tiledata_snapshot_valid;
extern uint8_t v2_orig_fs_after_173c7[0x6000];
extern bool v2_orig_fs_after_173c7_valid;
// Called from asm.cpp's INT 21h/48h handler after each successful DosMemAlloc: the returned segment and the 16-byte
// MCB header DOS wrote before it (replayed into the shadow buffers, so the comparisons see no MCB diffs).
void v2_record_alloc(uint16_t seg, const uint8_t* mcb_ptr);

// The VM replay verify — the mirror's handler run on the original's exact state: from the original's VM loop after
// each opcode, from its loc_142a2 (the object's es + pc at init), and per anim command.
void v2_vm_replay_verify(uint8_t* ds_before, uint8_t* ds_after, uint8_t* es_ptr, uint16_t obj_idx, int step, uint8_t opcode, uint16_t pc_before, uint16_t acc_before, uint16_t orig_pc_after, uint16_t orig_acc_after);
void v2_vm_verify_init(uint16_t obj_idx, uint16_t orig_es, uint16_t orig_pc, uint16_t orig_obj42);
void v2_vm_replay_anim_cmd(uint8_t* ds_before, uint8_t* ds_after, uint8_t* es_ptr, uint16_t obj_idx, uint8_t cmd, uint16_t bx_before, uint16_t bx_after);
extern int g_v2_verify_step;
// The VM traces of a frame, compared by index at the barrier: the original's lengths (reset before its main VM), its
// anim command count, the per-object step counter, a record of the collision VM's trace (from the sub_15569
// dispatcher after each opcode) and of the collision pass's write ring.
extern int orig_trace_len;
extern int orig_coll_trace_len;
extern int v2_orig_anim_cmd_count;
extern uint16_t v2_vm_step_per_obj[128];
void v2_coll_trace_record_orig(uint16_t obj, uint8_t opcode, uint16_t pc_before, uint16_t pc_after, uint8_t* ds);
void orig_coll_ring_push(int frame, uint16_t obj, uint16_t addr, uint8_t op, uint16_t pc, uint16_t pre, uint16_t post);
// The per-address write ring of the instrumented diagnostic addresses, and the command-queue log's entry of the
// original's side (the ADD word_2A66F sites).
void v2_log_write_ring(uint16_t addr, uint16_t old_val, uint16_t new_val, bool is_shadow, const char* src);
extern "C" void v2_cmdq_log_orig(int cmd, uint16_t wr_before, int step);
// The hang detector's blocking diagnostics, bumped by the original's sub_1797b and sub_10130 and by the render thread.
extern std::atomic<int64_t> v2_dbg_render_callback_calls;
extern std::atomic<int64_t> v2_dbg_word3287c_dec_calls;
extern std::atomic<int64_t> v2_dbg_sub10130_spins;
extern std::atomic<int64_t> v2_dbg_sub10130_exits;

// =====================================================================================================================
// The mirror's side of the comparisons
// =====================================================================================================================
// Post-init verification: compare all segments after init, before game loop
void v2_vm_verify_after_init(uint16_t ds_val);
// Post-game-loop verification
void v2_vm_verify_game_loop(uint16_t ds_val);
void v2_vm_verify_collision(uint16_t ds_val);
void v2_vm_verify_tilemap(uint16_t ds_val);
void v2_vm_verify_all_segments(uint16_t ds_val);
bool v2_ds_verify_skip(uint32_t i);   // the verify skip set, byte-granular (the V2_DSHASH=2 diagnostic of v2_render_funcs.cpp asks it)
// A record of the mirror's VM trace with the DS and object hashes taken before the opcode (the executors' G_POST,
// v2_vm_gen.h).
void v2_vm_trace_record_v2_ext(uint16_t obj, uint16_t step, uint8_t opcode, uint16_t pc_before, uint16_t pc_after, uint16_t acc_before, uint16_t acc_after, uint8_t* ds, uint32_t ds_hash_before, uint32_t obj_hash_before);
// The dirty-lag classification counters of the A2 pixel compare (printed by the headless render-diff summary).
extern uint64_t v2_render_lag_frames, v2_render_lag_px;

// The SFX audit: an event into the audit ring (source 0 = the original, 1 = the mirror) and the final dump at exit.
void v2_audit_log_sfx(uint8_t source, uint16_t seq, uint16_t obj);
void v2_audit_dump_final();
// The opcode coverage report and the phase-snapshot (PSNAP) summary at exit.
void v2_dump_opcode_coverage();
void v2_dump_psnap_summary();

// =====================================================================================================================
// Probes
// =====================================================================================================================
// (Task #21) the ring of one object's draw decisions on both sides — the traced object's index (env
// V2_OBJTRACE_DI; 0xFFFF = off) and a record.
extern "C" int v2_objtrace_di;
extern "C" void v2_objtrace(const char* tag, int a, int b, int c, int d);
// (#32) the flip ring's dump at exit: page flips and sub_10130 entries.
void v2_flipring_dump(void);
// The hardware watchpoint of the writer hunts (Linux; no-ops elsewhere): arm it on a byte, drain its samples.
void v2_hw_wp_arm(uint8_t* ptr, const char* label);
void v2_hw_wp_drain();
