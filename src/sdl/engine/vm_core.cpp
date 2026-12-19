// vm_core.cpp — the script VM: its state, the interpreter loop of one object (sub_1424c), the entry of the generated
// executors, the per-frame pass over the objects (sub_14207) and the tile-map accessors of the opcodes.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#ifndef _WIN32
#include <unistd.h>    // _exit, close, syscall — some libcs pull these in transitively, Ubuntu's does not.
#endif
#include <SDL2/SDL.h>
#include "engine/vm_core.h"
#include "debug/probes.h"
#include "engine/camera.h"
#include "engine/fntest.h"
#include "engine/level.h"
#include "engine/memory.h"
#include "engine/objects.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "engine/vm_ops.h"
#include "render.h"
#include "v2_ail_interp.h"
#include "v2_coop.h"   // UX stage 8: per-player input words / active vikings (inert with one player)
#include "v2_ds_layout.h"
#include "v2_fn_test.h"
#include "v2_gamestate.h"
#include "v2_obj_view.h"
#include "v2_orig.h"
#include "v2_render_funcs.h"
#include "verify/coverage.h"
#include "verify/vm_trace.h"

// ============================================================================
// V2 Animation VM — independent reimplementation of sub_14207/sub_1424c
//
// The original VM (sub_1424c) is a bytecode interpreter that processes
// animation scripts for dynamic objects (intro screens, cutscenes, etc.).
// It dispatches opcodes via the off_30CAC table (216 opcodes, 0x00-0xD7).
//
// This v2 version reads the SAME bytecode and game data from DS segment,
// but renders to v2_render_buf instead of drawBuffer.
//
// The original VM continues to run for the first window.
// This VM runs in parallel for the second window.
// ============================================================================

// #96: the interpreter loops survive ONLY for fn-test units (bytecode in a
// test segment outside the gen's domain). The unit runner raises this flag;
// battle builds keep it 0 and FATAL on any loop entry / gen miss.
int v2_fntest_loop_allowed = 0;
#ifdef V2_ONLY
// fn-test infrastructure lives in v2_fn_test.cpp + the m2c seg files, which
// are not part of the V2_ONLY build. The referencing paths are all gated by
// the oracle/verify context (never taken standalone) — link-level stubs.
int v2_fntest_vm_soft = 0;
extern "C" uint32_t v2_fntest_game_ds_linear(void) { return 0; }
#endif

uint16_t v2_pre_vm_32F_snapshot = 0; // ds:0x32F before pre-VM phase modifies it

// Accumulator lives in the active shadow DS at offset 0x8A — same as original.
// v2_vm_acc_base points to whichever shadow is active (main or replay).
// This ensures opcode handlers always write acc to the correct shadow.
uint8_t* v2_vm_acc_base = v2_vm_shadow_ds;   // extern in engine/vm_gen.h (V2AccProxy)
// struct V2AccProxy is defined in engine/vm_gen.h (the generated executors use the accumulator).
V2AccProxy v2_vm_accumulator;   // extern in engine/vm_gen.h

// Per-opcode execution trace for verification
// struct V2VMTraceEntry / V2_VM_TRACE_MAX: engine/vm_gen.h (the executors record into the ring).
V2VMTraceEntry v2_vm_trace[128][V2_VM_TRACE_MAX]; // per object slot (extern in engine/vm_gen.h)
int v2_vm_trace_count[128];   // extern in engine/vm_gen.h

// Per-object detailed trace: set v2_trace_object to object index (0,2,4,...) to log every opcode.
// Set to 0xFFFF to disable. Traces to stderr with PC, opcode, accumulator, key DS reads.
uint16_t v2_trace_object = 0xFFFF;   // extern in engine/vm_gen.h (G_POST)

// Carries the shadow DI across objects within a VM pass (task #15): the
// dispatcher itself never writes di, so each object's entry di is the
// previous object's exit di / the priority-loop counter at sub_14207.
uint16_t v2_vm_di_track = 0;

void v2_vm_pass_14207_init(uint8_t* ds) {
    v2_clear_velocities_15517(ds);
    v2gs(ds).prio_count(0);        // word_28856 = 0
    v2gs(ds).coll_phase(0);        // word_28870 = 0
}

// sub_14207 (eip 0x4207..0x424B): sub_15517 + the full per-object VM sweep
// with the priority drain queue. Extracted from THREE drifted inline copies
// (task #31): the inlines hoisted the [376] drain bound — orig CMP di,[376]
// re-reads it LIVE every iteration (a drained object's spawn op at
// op site can append to the queue mid-drain). [372] is also
// re-read live (op_14 creates objects).
void v2_vm_pass_14207(uint8_t* shadow) {
    v2_vm_pass_14207_init(shadow);
    for (uint16_t si_v = 0; si_v < v2gs(shadow).obj_count(); si_v += 2) {
        v2_vm_execute_object(shadow, si_v);
        if (v2gs(shadow).prio_count() != 0) {
            // Priority drain — orig loops on the DI REGISTER (eip 0x4224-0x4239):
            //   MOV di,0; loc_14227: si=[di+0x378]; CALL sub_1424c; INC di;
            //   CMP di,[0x376] (live); JL loc_14227.
            // di lives THROUGH the call: an opcode writing di inside the
            // drained object (ch3 field address etc.) skews the counter — the
            // orig then exits early / indexes [di+0x378] by the skewed value.
            // Divergence #28: v2 used an independent C counter here.
            v2_vm_di_track = 0;                                   // MOV di,0
            while (true) {
                uint16_t di = v2_vm_di_track;
                uint16_t pobj = *(uint16_t*)(shadow + (uint16_t)(di + DS_PRIO_QUEUE)) & 0xFF;
                v2_vm_execute_object(shadow, pobj);               // may skew di_track
                v2_vm_di_track = (uint16_t)(v2_vm_di_track + 1);  // INC di
                if (!((int16_t)v2_vm_di_track <
                      (int16_t)v2gs(shadow).prio_count()))     // live CMP/JL
                    break;
            }
            v2gs(shadow).prio_count(0);
        }
    }
}
void v2_fntest_call_sub_14207(uint8_t* test_shadow) {
    // Same VM environment as v2_fntest_call_vm_exec: selftest bypasses game
    // init (optable), the accumulator lives in the case image, VM FATALs are
    // soft, and segment resolution is linear for oracle parity.
    v2_vm_init_table();
    uint8_t* saved_acc_base = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    v2_fntest_vm_soft = 1;
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;
    v2_vm_di_track = 0;      // oracle io_regs enter with di=0 (task #15)
    v2_vm_pass_14207(test_shadow);
    v2_replay_verify_active = saved_rv;
    v2_vm_acc_base = saved_acc_base;
}

// Per-frame update: PERSISTENT shadow — NO memcpy from real DS.
// v2 maintains its own state. Only trace counters and real_ds_ptr updated.
static void v2_vm_frame_update(uint8_t* ds) {
    // No sync copies needed — v2 runs in separate thread with barrier synchronization.
    // Each phase runs at the same time as the original → no timing artifacts.
    v2_vm_acc_base = v2_vm_shadow_ds;

    // Stage 4 II.c: evacuated members must equal their image bytes on every
    // frame boundary — any divergence means a writer bypassed the view.
    // wave 13 proof mode: V2_GS_IMAGE_REBUILD=1 rewrites the image FROM the
    // members first — a green full corpus in this mode proves the members
    // are the authoritative carrier (no reader depends on an image byte the
    // carrier cannot reproduce).
    // Under the sound driver's lock (2026-10-07): in the game build the driver's
    // timer ticks run on the audio thread and store into the ail_seq_states member
    // — the image byte, then the carrier's (v2_ail_native.cpp fw8) — so the check
    // must not read between the two (the first run without the lock: FATAL evac
    // desync at 9980, member 0000 / image 0064, a volume ramp's word mid-store).
    v2_ail_interp_lock();
    {
        static int _irb = -1;
        if (_irb < 0) _irb = getenv("V2_GS_IMAGE_REBUILD") ? 1 : 0;
        if (_irb) v2_gs_image_render(v2_vm_shadow_ds);
    }
    v2_gs_evac_check(v2_vm_shadow_ds);
    v2_ail_interp_unlock();


    // word_3287C (DS:0xA39C): NOT reset here anymore. Render thread (under
    // shared mutex with orig render_callback) DECs shadow[0xA39C] atomically
    // with real[0xA39C] — manual reset was a legacy workaround that broke
    // synchronization. v2 now tracks orig tick-for-tick.

    // No level detection heuristics — level loading is driven by game logic
    // (sub_11080 → sub_111b1 → sub_11204 → v2_read_chunk).

    memset(v2_vm_trace_count, 0, sizeof(v2_vm_trace_count));
#ifndef V2_ONLY
    v2_vm_real_ds_ptr = ds;
#endif
}

// Combined: init or update
void v2_vm_reset_frame_state(uint8_t* ds) {
    // v2_startup handles initialization via v2_load_exe_ds + sub_12948..sub_108b8.
    // If shadow not initialized yet, v2_startup will handle it.
    v2_vm_frame_update(ds);
}

// ============================================================================
// VM State — struct V2VM is defined in engine/vm_gen.h (shared with the generated
// executors' translation units src/sdl/gen/exec_01cN.cpp).
// ============================================================================

// ObjRef backend (declared in v2_obj_view.h): forwards through the VM
// accessors (shadow bounds check + single write path).
uint16_t ObjRef::u16(uint16_t col) const { return vm.ds_read((uint16_t)(slot + col)); }
void     ObjRef::w16(uint16_t col, uint16_t v) const { vm.ds_write((uint16_t)(slot + col), v); }

// ============================================================================
// Opcode table (216 entries)
// ============================================================================
V2VMOpFn v2_vm_optable[256];
bool v2_vm_table_initialized = false;

// ============================================================================
// Tile map helper functions — exact replicas of original sub_141ba/b3/e0/13fc2
// ============================================================================

// sub_141ba: Read tile from tile map at (si, di). Returns full 16-bit tile word.
// Bounds-checks si against ds:0x25DC, di against ds:0x25DE.
// Out of bounds: returns 0x400 (si) or 0 (di).
uint16_t v2_vm_tile_read_141ba(V2VM& vm, uint16_t si, uint16_t di) {
    if (si >= vm.ds_read(DS_MAP_BP)) return 0x400;   // bounds exits leave DI
    if (di >= vm.ds_read(DS_MAP_HEIGHT)) return 0;
    uint16_t di2 = di << 1;
    uint16_t si2 = si << 1;
    si2 += vm.ds_read((uint16_t)(di2 - LUT_ROW_BASE));
    vm.di_track = di2;   // orig SHL di,1 on the success path (task #15)
    vm.si_track = si2;   // orig si*2 + row base
    // fn-test: a unit may point [2E63] at the game DS segment (see
    // v2_fntest_ds_seg_override) — read the scratch DS then, like the
    // oracle reads its own DS image through raddr.
    if (v2_fntest_ds_seg_override && v2_fntest_ds_seg_ptr &&
        vm.ds_read(DS_SEG_TILEMAP) == v2_fntest_ds_seg_override) {
        return *(uint16_t*)(v2_fntest_ds_seg_ptr + si2);
    }
    // fn-test parity: like v2_resolve_segment, read the tilemap segment
    // [ds:0x2E63] linearly from m2c::m (the oracle's raddr does exactly
    // that; the shadow tilemap is not populated in the selftest process).
    if (v2_replay_verify_active && v2_m2c_base) {
        return *(uint16_t*)(v2_m2c_base
                            + ((uint32_t)vm.ds_read(DS_SEG_TILEMAP) << 4) + si2);
    }
    // Read from shadow tile map
    if (v2_tilemap_shadow_valid && si2 < V2_TILEMAP_SHADOW_SIZE - 1) {
        return *(uint16_t*)(v2_vm_shadow_tilemap + si2);
    }
    return 0;
}

// sub_141b3: Read tile index (lower 10 bits) at (si, di).
uint16_t v2_vm_tile_low_141b3(V2VM& vm, uint16_t si, uint16_t di) {
    return v2_vm_tile_read_141ba(vm, si, di) & 0x3FF;
}

// sub_141a7: Read tile TYPE at (si, di) — 141ba word, then
// AND 0xFC00; XCHG ah,al; SHR ax,2 (== high 6 bits >> 10, in place).
uint16_t v2_vm_tile_type_141a7(V2VM& vm, uint16_t si, uint16_t di) {
    uint16_t t = (uint16_t)(v2_vm_tile_read_141ba(vm, si, di) & 0xFC00);
    t = (uint16_t)((t >> 8) | (t << 8));   // XCHG ah, al
    return (uint16_t)(t >> 2);
}

// sub_14199: Read tile TYPE at PIXEL coords — PUSH si/di; si>>=4; di>>=4;
// CALL 141a7; POP di/si (caller's registers preserved — by-value here).
static uint16_t v2_vm_tile_type_px_14199(V2VM& vm, uint16_t si, uint16_t di) {
    return v2_vm_tile_type_141a7(vm, (uint16_t)(si >> 4), (uint16_t)(di >> 4));
}

// sub_141e0: Write tile word ax to tile map at (si, di).
// push si, di; di*=2; si*=2; si+=ds:[di-0x7098]; es=ds:0x2E63; es:[si]=ax; pop di, si.
void v2_vm_tile_write_141e0(V2VM& vm, uint16_t si, uint16_t di, uint16_t ax) {
    // Write to shadow tile map (not real memory — original handles the real tile map).
    uint16_t di2 = di << 1;
    uint16_t si2 = si << 1;
    si2 += vm.ds_read((uint16_t)(di2 - LUT_ROW_BASE));
    // fn-test: [2E63]→game-DS override (see 141ba) — mirror the write into
    // the scratch DS so it is compared byte-for-byte against the oracle's.
    if (v2_fntest_ds_seg_override && v2_fntest_ds_seg_ptr &&
        vm.ds_read(DS_SEG_TILEMAP) == v2_fntest_ds_seg_override) {
        *(uint16_t*)(v2_fntest_ds_seg_ptr + si2) = ax;
        return;
    }
    if (v2_tilemap_shadow_valid && si2 < V2_TILEMAP_SHADOW_SIZE - 1) {
        *(uint16_t*)(v2_vm_shadow_tilemap + si2) = ax;
    }
}

// sub_13fc2: Mark tile dirty — writes to DS tracking arrays + VGA pages.
// Writes: ds:0x32, ds:0x6C, ds:0x6E, tracking arrays at ds:[bx-0x78C*], ds:0x8734.
// Also writes 4 tile words to FS (VGA) pages — skipped for v2.
// Called with si=X_tile, di=Y_tile, ax=tile_value.
int v2_13fc2_count = 0;
void v2_vm_tile_dirty_13fc2(V2VM& vm, uint16_t si, uint16_t di, uint16_t ax) {
    v2_13fc2_count++;
    vm.ds_write(DS_MODE_WORD, ax);
    uint16_t x_pix = si << 4;   // si * 16
    uint16_t y_pix = di << 4;   // di * 16
    vm.ds_write(DS_TEXT_COL, x_pix);
    vm.ds_write(DS_TEXT_ROW, y_pix);

    // Compute tile position for VGA page
    uint16_t di_q = y_pix >> 2;
    uint16_t si_q = x_pix >> 2;
    uint16_t row_base = vm.ds_read((uint16_t)(di_q - LUT_ROW_BASE));
    uint16_t bp_val = (row_base << 1) + si_q;

    // FS writes: original reads 4 tile words from ES (tilemap), writes to FS (render tilemap)
    // with OR 1 (dirty bit) at VGA page addresses.
    // ES = ds:0x2E63, FS = ds:0x2E69. May be same or different segments.
    // bx = (tile_value & 0x3FF) * 8 + ds:0x2E65
    // Page 1: fs:[bp] = es:[bx] | 1, fs:[bp+2] = es:[bx+2] | 1
    // Page 2: bp += ds:0x8F6C; fs:[bp] = es:[bx+4] | 1, fs:[bp+2] = es:[bx+6] | 1
    // v2: write to shadow tilemap (covers both ES and FS if same segment).
    // If FS != ES, verify_fs_vs_es will detect the difference.
    {
        // Original: bx = (ax & 0x3FF) * 8. Reads from GS tiledata at ds:[bx + ds:0x2E65].
        // BUT: the READ source is NOT tilemap — it's the GS tiledata area appended TO tilemap
        // at offset ds:0x2E65 (= decompressed tilemap size, where GS→ES copy was placed).
        // Reads: es:[bx], es:[bx+2], es:[bx+4], es:[bx+6] (from tilemap segment = GS copy area)
        // Writes: fs:[bp], fs:[bp+2], fs:[bp+stride], fs:[bp+stride+2] (to FS render tilemap)
        uint16_t bx_tile = (ax & 0x3FF) << 3;
        bx_tile += vm.ds_read(DS_DECOMP_DI_END);
        // READ from tilemap (ES) at GS copy area
        uint16_t w0 = *(uint16_t*)(v2_vm_shadow_tilemap + bx_tile);
        uint16_t w1 = *(uint16_t*)(v2_vm_shadow_tilemap + bx_tile + 2);
        uint16_t w2 = *(uint16_t*)(v2_vm_shadow_tilemap + bx_tile + 4);
        uint16_t w3 = *(uint16_t*)(v2_vm_shadow_tilemap + bx_tile + 6);
        // WRITE to FS (render tilemap) with dirty bit OR 1
        // Page 1: fs:[bp], fs:[bp+2]
        *(uint16_t*)(v2_vm_shadow_fs + bp_val) = w0 | 1;
        *(uint16_t*)(v2_vm_shadow_fs + (uint16_t)(bp_val + 2)) = w1 | 1;
        // Page 2: fs:[bp + stride], fs:[bp + stride + 2]
        uint16_t bp2 = bp_val + vm.ds_read(DS_FS_PAGE_STRIDE);
        *(uint16_t*)(v2_vm_shadow_fs + bp2) = w2 | 1;
        *(uint16_t*)(v2_vm_shadow_fs + (uint16_t)(bp2 + 2)) = w3 | 1;
        vm.si_track = w3;   // orig: last MOV si, es:[bx+6] (task #15)
    }

    // Tracking arrays: store tile position + pixel coords.
    // NOTE: orig writes bp AFTER `add bp, ds:8F6Ch` (= bp_val + stride = bp2).
    // (eip 0x4035 in sub_13fc2: mov [bx-0x78CA], bp — bp here is post-add).
    uint16_t bp_after = bp_val + vm.ds_read(DS_FS_PAGE_STRIDE);
    uint16_t cx_count = vm.ds_read(DS_COUNTER_8734);
    uint16_t bx_idx = cx_count << 1;
    vm.ds_write((uint16_t)(bx_idx - 0x78CA), bp_after);
    vm.ds_write((uint16_t)(bx_idx - 0x78C8), x_pix);
    vm.ds_write((uint16_t)(bx_idx - 0x78C6), y_pix);

    // Register exits (task #15): orig SHL di,4 / SHR di,2 leaves di = di*4;
    // si ends as the last tile word read (es:[bx+6]); the bounds-check tail
    // (0x4047-0x406C) touches neither.
    vm.di_track = (uint16_t)(di << 4) >> 2;
    // w3 only exists on the tilemap-valid path; mirror orig: si written there.

    // Viewport bounds check — increment counter by 3 if tile visible
    uint16_t vx = (uint16_t)(x_pix - vm.ds_read(DS_VIEWPORT_X) + 0x10);
    if (vx <= (uint16_t)(v2_view_w + 0x20)) {   // 0x160 = W + 0x20
        uint16_t vy = (uint16_t)(y_pix - vm.ds_read(DS_VIEWPORT_Y) + 0x10);
        if (vy <= 0xD0) {
            vm.ds_write(DS_COUNTER_8734, cx_count + 3);
        }
    }
}
// Unit 127: sub_13fc2 — mark tile dirty (FS quad write + tracking arrays).
// Returns (di_track << 16) | si_track for the #15 register channel.
uint32_t v2_fntest_call_sub_13fc2(uint8_t* test_shadow, uint16_t ax, uint16_t si, uint16_t di) {
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    v2_vm_tile_dirty_13fc2(vm, si, di, ax);
    return ((uint32_t)vm.di_track << 16) | vm.si_track;
}

// Wave B1b: tile helpers (sub_14199/141a7/141b3/141ba/141e0 mirrors).
// which: 0=141ba word, 1=141b3 low10, 2=141a7 type, 3=14199 type@pixel,
// 4=141e0 write (ax_in). Units point [2E63] at the game DS segment via
// v2_fntest_ds_seg_override, so reads/writes hit the scratch image.
void v2_fntest_call_tile(int which, uint8_t* test_shadow,
                                    uint16_t si, uint16_t di, uint16_t ax_in,
                                    uint16_t* out_ax) {
    V2VM vm{};
    vm.ds = test_shadow; vm.shadow = test_shadow;
    vm.es = test_shadow;
    vm.cs_base = v2_m2c_base ? v2_m2c_base + 0x1A20 : nullptr;
    vm.obj = 6; vm.pc = 0; vm.running = true; vm.carry = false; vm.slot = 3;
    uint8_t* saved_acc = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    uint16_t r = ax_in;
    switch (which) {
    case 0: r = v2_vm_tile_read_141ba(vm, si, di); break;
    case 1: r = v2_vm_tile_low_141b3(vm, si, di); break;
    case 2: r = v2_vm_tile_type_141a7(vm, si, di); break;
    case 3: r = v2_vm_tile_type_px_14199(vm, si, di); break;
    case 4: v2_vm_tile_write_141e0(vm, si, di, ax_in); break;
    }
    if (out_ax) *out_ax = r;
    v2_vm_acc_base = saved_acc;
}
// Class-B: per-object VM exec (v2_vm_execute_object, below).
// v2_vm_accumulator is a file-scope global carried across opcodes — reset it
// so each synthetic case starts from the canonical zero accumulator.
void v2_fntest_call_vm_exec(uint8_t* test_shadow, uint16_t si) {
    v2_vm_init_table();      // selftest bypasses the game init that fills the optable
    // The accumulator lives at DS:0x8A (macro over v2_vm_acc_base) — point it
    // at the case image for the call so acc is part of the compared DS state,
    // exactly like the oracle (whose opcodes use ds:0x8A too).
    uint8_t* saved_acc_base = v2_vm_acc_base;
    v2_vm_acc_base = test_shadow;
    v2_fntest_vm_soft = 1;   // VM FATALs (op>0xD7 etc.) become soft aborts (→2)
    // Segment parity with the oracle: resolve EVERY segment linearly into
    // m2c::m (the oracle's raddr does exactly that). Without this, seg values
    // that happen to equal a zeroed shadow-segment key (e.g. es=[ds:0x2E67]=0
    // in a spawn path) would resolve to a v2 shadow buffer while the oracle
    // reads real low memory — incomparable.
    bool saved_rv = v2_replay_verify_active;
    v2_replay_verify_active = true;
    v2_vm_di_track = 0;      // oracle io_regs enter with di=0 (task #15)
    v2_vm_execute_object(test_shadow, si);
    v2_replay_verify_active = saved_rv;
    v2_vm_acc_base = saved_acc_base;
}

// ============================================================================
// Execute VM for one animation object
// ============================================================================

// ============================================================================
// Stage 3A gencode: transpiled object code (fetch-decode loop unrolled into
// direct handler calls with static control flow). The generated functions
// live in src/sdl/gen/*.gen.inc, compiled per chunk in src/sdl/gen/exec_01cN.cpp (the
// handlers they call have external linkage). G_PRE/G_POST reproduce the interpreter loop's per-opcode side
// channels exactly (si_track seed, hash-before snaps, trace_record_v2_ext,
// per-slot trace ring), so a gencode binary verifies against the real side
// through the standard canon. Unknown pc returns false — the caller resumes
// the classic interpreter loop on coherent vm state.
// ============================================================================
#ifdef V2_GENCODE
int v2_gencode_enabled() {
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("V2_GENCODE");
        on = (e && *e == '0') ? 0 : 1;
    }
    return on;
}
// G_PRE / G_POST / V2_GEN_HASHSNAP / V2_GEN_TRACES — the executor macros — live in
// engine/vm_gen.h with the generated executors (built per chunk in src/sdl/gen/exec_01cN.cpp).

// The executors themselves are compiled per chunk: src/sdl/gen/exec_01cN.cpp
// includes chunk_01cN.gen.inc + anim_01cN.gen.inc and exports the _entry points.

bool v2_gen_anim_dispatch(V2VM& vm, uint16_t& anim_bx, int& max) {
    if (!v2_gencode_enabled() || v2_gen_tmpl_dirty) return false;
    { static bool _logged = false;
      if (!_logged) { _logged = true;
          fprintf(stderr, "V2-GEN: anim dispatch active (chunk 0x%X, bx=%04X)\n",
                  v2gs(vm.shadow).template_chunk(), anim_bx); } }
    switch (v2gs(vm.shadow).template_chunk()) {
    case 0x1C1: return v2_gen_anim_1c1_entry(vm, anim_bx, max);
    case 0x1C2: return v2_gen_anim_1c2_entry(vm, anim_bx, max);
    case 0x1C3: return v2_gen_anim_1c3_entry(vm, anim_bx, max);
    case 0x1C4: return v2_gen_anim_1c4_entry(vm, anim_bx, max);
    case 0x1C5: return v2_gen_anim_1c5_entry(vm, anim_bx, max);
    case 0x1C6: return v2_gen_anim_1c6_entry(vm, anim_bx, max);
    default: return false;
    }
}

#endif // V2_GENCODE

void v2_vm_execute_object(uint8_t* shadow, uint16_t obj_idx) {
    v2_trace_object_env_init();

    uint16_t code_seg = *(uint16_t*)(shadow + obj_idx + OBJ_CODE_SEG);
    if (!code_seg) return;

    // Debug: verify shadow vs real DS for animation update flag
    if (v2_vm_real_ds_ptr) {
        uint8_t* real = v2_vm_real_ds_ptr;
        uint16_t shadow_flags = *(uint16_t*)(shadow + obj_idx + OBJ_FLAGS);
        uint16_t real_flags = *(uint16_t*)(real + obj_idx + OBJ_FLAGS);
        uint16_t shadow_32F = v2gs(shadow).transition();
        uint16_t real_32F = v2gs(real).transition();
        bool shadow_update = (shadow_flags & 0x200) || (shadow_32F != 0);
        bool real_update = (real_flags & 0x200) || (real_32F != 0);
        if (obj_idx == 0 && shadow_update != real_update) {
            // ds:0x32F can differ at this verify point because v2 pre-VM INC's it
            // before original's sub_10138 does. Use snapshot taken before pre-VM.
            uint16_t snap_32F = v2_pre_vm_32F_snapshot;
            bool snap_update = (shadow_flags & 0x200) || (snap_32F != 0);
            if (snap_update != real_update) {
                static bool flag_dbg = false;
                if (!flag_dbg) {
                    flag_dbg = true;
                    printf("V2-VM: FLAG MISMATCH obj=0: shadow=0x%04X/0x%04X(snap:%04X) real=0x%04X/0x%04X\n",
                           shadow_flags, shadow_32F, snap_32F, real_flags, real_32F);
                }
            }
        }
    }

    // Exact replica of sub_1424c init logic:
    // 1. Check timer flag (0x1000) + timer countdown
    uint16_t flags = *(uint16_t*)(shadow + obj_idx + OBJ_FLAGS);
    if (flags & 0x1000) {
        uint16_t timer = *(uint16_t*)(shadow + obj_idx + OBJ_TIMER);
        if (timer != 0) {
            // Original: DEC [si+0x1715] then FALL THROUGH to loc_14266 (continue VM processing).
            // Does NOT skip execution — timer is just decremented.
            ObjMem{shadow, (uint16_t)(obj_idx)}.w16(OBJ_TIMER, timer - 1);
        }
    }

    // 2. Store current obj to ds:0x42
    v2gs(shadow).cur_obj(obj_idx);
    V2CoopExecGuard _coop_exec(obj_idx);    // co-op (v2_coop.h): this object's view of the input words while its code runs

    // 3. Clear ds:0x38E
    v2gs(shadow).coll_bit_idx(0);

    int slot = obj_idx / 2;
    if (slot >= 128) return;

    // Record pre-animation DS hash (opcode=0xFE marker, before animation update)
#ifndef V2_ONLY
    // Trace records are only consumed by trace_compare (needs orig side) —
    // skipped in V2_ONLY like the per-opcode record below (64KB memcpy each).
    v2_vm_trace_record_v2(obj_idx, v2_vm_step_per_obj[slot], 0xFE,
                          0, 0, 0, 0, shadow); // opcode 0xFE = pre-anim marker
#endif

    // 4. Exact replica of sub_1424c loc_14270..loc_142a2
    // loc_14270: es = ds:[si+0x1355]  — ALWAYS set from code_seg
    uint16_t es_seg = code_seg;

    // loc_14274: test [si+0x1585], 0x200; JNZ → animation update
    // loc_1427C: cmp ds:0x32F, 0; JZ → skip to loc_142a2
    bool anim_update = (flags & 0x200) || v2gs(shadow).transition() != 0;
    if (anim_update) {
        uint16_t anim_idx = *(uint16_t*)(shadow + obj_idx + OBJ_ANIM_IDX);
        if (anim_idx & 0x8000) return;
        uint16_t bx_anim = anim_idx * 0x15;
        uint16_t anim_seg = v2gs(shadow).seg_anim();
        es_seg = anim_seg;
        uint8_t* anim_es = v2_resolve_segment(anim_seg, shadow);
        uint16_t new_pc = *(uint16_t*)(anim_es + bx_anim + 3);
        ObjMem{shadow, (uint16_t)(obj_idx)}.w16(OBJ_PC, new_pc);
    }

    // loc_142a2: bx = [si+0x132D]  — read PC from shadow (may have been updated above)
    uint16_t init_pc = *(uint16_t*)(shadow + obj_idx + OBJ_PC);

    V2VM vm;
    vm.ds = shadow;      // Full 64KB shadow — all reads/writes go through shadow
    vm.shadow = shadow;
    vm.es = v2_resolve_segment(es_seg, shadow);
    vm.cs_base = v2_m2c_base ? v2_m2c_base + 0x1A20 : nullptr; // seg000 CS base
    vm.obj = obj_idx;
    vm.slot = slot;
    vm.running = true;
    vm.carry = false;
    vm.pc = init_pc;

    int max_ops = 10000; // safety limit
#ifdef V2_GENCODE
    // Stage 3A / #96: transpiled dispatch for the world template chunk.
    // The generated model is TOTAL (rec_scan entries + anim continuations;
    // fallback counter 0/0 across canon 58 + monkey 37) — a false return
    // (pc outside the model) is a hard bug, not a fallback case.
    if (v2_gencode_enabled() && !v2_gen_tmpl_dirty
        && es_seg != 0 && es_seg == v2gs(shadow).seg_anim()) {
        bool g_ok = false, g_known = true;
        switch (v2gs(shadow).template_chunk()) {
        case 0x1C1: g_ok = v2_gen_exec_1c1_entry(vm, max_ops); break;
        case 0x1C2: g_ok = v2_gen_exec_1c2_entry(vm, max_ops); break;
        case 0x1C3: g_ok = v2_gen_exec_1c3_entry(vm, max_ops); break;
        case 0x1C4: g_ok = v2_gen_exec_1c4_entry(vm, max_ops); break;
        case 0x1C5: g_ok = v2_gen_exec_1c5_entry(vm, max_ops); break;
        case 0x1C6: g_ok = v2_gen_exec_1c6_entry(vm, max_ops); break;
        default: g_known = false; break;   // synthetic fn-test worlds
        }
        if (g_known) {
            if (!g_ok && !v2_fntest_loop_allowed) {
                fprintf(stderr, "FATAL: #96 pc 0x%04X outside the generated model "
                        "(obj=%d tmpl=0x%04X) — interpreter loop is retired\n",
                        vm.pc, obj_idx, v2gs(shadow).template_chunk());
                need_quit = true; SDL_Delay(50); _exit(1);
            }
            if (g_ok) return;   // gen path is complete
            // fn-test: fall through to the loop below (unit worlds may stitch
            // template pcs the model doesn't claim).
        }
        // unknown chunk: synthetic world — loop below (guarded).
    }
    // #96: the interpreter loop survives ONLY for the fn-test units (their
    // bytecode lives in a test segment the gen cannot claim) and, #112 tail,
    // for a modded template chunk (v2_gen_tmpl_dirty). Battle builds on canon
    // data never reach it — guard against silent regressions.
    if (v2_gencode_enabled() && !v2_fntest_loop_allowed && !v2_gen_tmpl_dirty) {
        fprintf(stderr, "FATAL: #96 interpreter loop entered outside fn-test "
                "(obj=%d es=%04X pc=%04X)\n", obj_idx, es_seg, init_pc);
        need_quit = true; SDL_Delay(50); _exit(1);
    }
#endif
    while (vm.running && max_ops-- > 0) {
        v2_interp_fallback_note(0, vm.pc);   // #96 probe: ops executed by the loop
        uint16_t pc_before = vm.pc;
        uint16_t acc_before = v2_vm_accumulator; // save BEFORE opcode
        // Snapshot DS hashes BEFORE opcode runs — used for hash-before verify.
        // Skipped in V2_ONLY: traces are never compared, hashes are pure overhead
        // (~64KB scan per opcode ≈ 100MB/frame at 1600 ops/frame).
#ifndef V2_ONLY
        uint32_t ds_hash_before_snap = v2_ds_hash(shadow);
        uint32_t obj_hash_before_snap = v2_obj_hash(shadow, obj_idx);
#else
        uint32_t ds_hash_before_snap = 0;
        uint32_t obj_hash_before_snap = 0;
#endif
        (void)ds_hash_before_snap; (void)obj_hash_before_snap;
        uint8_t opcode = vm.read_u8();
        // Stage-1 disassembler ground truth (V2_PC_DUMP): shared helper —
        // the gencode path records the same stream from G_PRE.
        v2_pcdump_note(shadow, pc_before, opcode);
        // Orig loc_142A6: MOV si,es:[bx]; AND si,0xFF; SHL si,1 — si enters
        // every handler as opcode*2 (task #15 shadow-register model).
        vm.si_track = (uint16_t)(opcode << 1);

        if (opcode > 0xD7) {
            if (v2_fntest_vm_soft) { v2_fntest_vm_soft = 2; return; }  // fn-test: soft abort → runner scores it
            fprintf(stderr, "FATAL: VM opcode 0x%02X > 0xD7 at pc=%04X obj=%d\n", opcode, pc_before, obj_idx);
            need_quit = true; SDL_Delay(50); _exit(1);
        }
        if (!v2_vm_optable[opcode]) {
            if (v2_fntest_vm_soft) { v2_fntest_vm_soft = 2; return; }
            fprintf(stderr, "FATAL: unimplemented VM opcode 0x%02X at pc=%04X obj=%d\n", opcode, pc_before, obj_idx);
            need_quit = true; SDL_Delay(50); _exit(1);
        }
        v2_vm_optable[opcode](vm);

        // Per-object detailed trace (configurable via v2_trace_object)
        if (obj_idx == v2_trace_object) {
            fprintf(stderr, "V2-OBJ-TRACE: obj=%02X op=%02X pc=%04X→%04X acc=%04X→%04X es=%04X\n",
                obj_idx, opcode, pc_before, vm.pc, acc_before, (uint16_t)v2_vm_accumulator,
                *(uint16_t*)(shadow + obj_idx + OBJ_CODE_SEG));
        }

#ifndef V2_ONLY
        // Record trace entry for ALL opcodes — used by trace_compare to find first
        // divergence between orig and v2. Heavy: 64KB memcpy + 4 hashes per opcode
        // (~1600 ops/frame ≈ 100MB+hash work/frame). Skipped in V2_ONLY where orig
        // isn't running and traces are never compared.
        {
          v2_vm_trace_record_v2_ext(obj_idx, v2_vm_step_per_obj[vm.slot]++, opcode,
                                pc_before, vm.pc, acc_before, v2_vm_accumulator, shadow,
                                ds_hash_before_snap, obj_hash_before_snap);
        }
#endif

        // Record trace for per-opcode verification
        int& cnt = v2_vm_trace_count[vm.slot];
        if (cnt < V2_VM_TRACE_MAX) {
            v2_vm_trace[vm.slot][cnt].opcode = opcode;
            v2_vm_trace[vm.slot][cnt].pc_before = pc_before + 1;
            v2_vm_trace[vm.slot][cnt].pc_after = vm.pc;
            v2_vm_trace[vm.slot][cnt].acc_before = acc_before;
            v2_vm_trace[vm.slot][cnt].acc_after = v2_vm_accumulator;
            // Compute es segment value from vm.es pointer
            v2_vm_trace[vm.slot][cnt].es_seg = (uint16_t)((vm.es - v2_m2c_base) >> 4);
            cnt++;
        }
    }
    v2_vm_di_track = vm.di_track;   // persist exit di for the next object (task #15)
}
