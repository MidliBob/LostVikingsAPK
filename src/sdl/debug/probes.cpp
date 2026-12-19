// probes.cpp — debug probes: the write ring, the hardware watchpoint, the flip ring, the object trace.
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <set>
#ifndef _WIN32
#include <unistd.h>    // _exit, close, syscall — some libcs pull these in transitively, Ubuntu's does not.
#endif
#include <SDL2/SDL.h>
#include "debug/probes.h"
#include "app/lvx.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/objects.h"
#include "engine/vm_gen.h"   // V2VM + everything the generated executors (src/sdl/gen/exec_01cN.cpp) share with this file
#include "engine/vm_ops_logic.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_render_funcs.h"

V2ObjTrace v2_objtrace_ring[256];
uint32_t v2_objtrace_n = 0;
// Traced object index (env V2_OBJTRACE_DI, default 0x48).
int v2_objtrace_di = 0xFFFF;  // #40 flag: default OFF (was 0x48); env V2_OBJTRACE_DI re-enables the per-object diagnostic trace
void v2_objtrace(const char* tag, int a, int b, int c, int d) {
    static int _init = 0;
    if (!_init) {
        _init = 1;
        if (const char* e = getenv("V2_OBJTRACE_DI")) v2_objtrace_di = (int)strtol(e, 0, 0);
        fprintf(stderr, "OBJTRACE-DI=%02X\n", v2_objtrace_di);
    }
    V2ObjTrace& e = v2_objtrace_ring[v2_objtrace_n % 256];
    e.seq = v2_objtrace_n++;
    snprintf(e.tag, sizeof(e.tag), "%s", tag);
    e.a = (int16_t)a; e.b = (int16_t)b; e.c = (int16_t)c; e.d = (int16_t)d;
}
// Task #19 aid: env V2_PIXWATCH=<y*320+x> — print every stage (across ALL
// render passes) that changes that v2_render_buf pixel.
void v2_pixwatch_stage(const char* stage) {
    static long _pw = -2;
    static uint8_t _pw_last = 0;
    if (_pw == -2) { const char* e = getenv("V2_PIXWATCH"); _pw = e ? strtol(e, 0, 0) : -1; }
    if (_pw < 0) return;
    uint8_t cur = v2_render_buf[_pw];
    if (cur != _pw_last) {
        fprintf(stderr, "PIXWATCH[%s]: %02X -> %02X\n", stage, _pw_last, cur);
        _pw_last = cur;
    }
}
// Env override (diagnostics): V2_TRACE_OBJECT=hex object index.
void v2_trace_object_env_init() {
    static bool done = false;
    if (done) return;
    done = true;
    const char* e = getenv("V2_TRACE_OBJECT");
    if (e) v2_trace_object = (uint16_t)strtoul(e, nullptr, 16);
}

// ============================================================================
// Ring buffer: writes to ds:0x91A4 (ALT byte_31684) and ds:0x302 (word_287E2)
// Used to find divergence root cause between orig and shadow.
// ============================================================================
struct V2WriteRingEntry {
    uint32_t frame;
    uint32_t time_ms;
    uint16_t addr;
    uint16_t old_val;
    uint16_t new_val;
    bool is_shadow;       // true=shadow, false=real
    const char* src_label; // static string from caller
};
static const int V2_WRITE_RING_SIZE = 256;
static V2WriteRingEntry v2_write_ring[V2_WRITE_RING_SIZE] = {};
static int v2_write_ring_head = 0;


void v2_log_write_ring(uint16_t addr, uint16_t old_val, uint16_t new_val,
                       bool is_shadow, const char* src) {
    static SDL_mutex* mu = SDL_CreateMutex();
    SDL_LockMutex(mu);
    int i = v2_write_ring_head;
    v2_write_ring[i].frame = (uint32_t)v2_dbg_pre_vm_iter;
    v2_write_ring[i].time_ms = SDL_GetTicks();
    v2_write_ring[i].addr = addr;
    v2_write_ring[i].old_val = old_val;
    v2_write_ring[i].new_val = new_val;
    v2_write_ring[i].is_shadow = is_shadow;
    v2_write_ring[i].src_label = src ? src : "?";
    v2_write_ring_head = (i + 1) % V2_WRITE_RING_SIZE;
    SDL_UnlockMutex(mu);
}

void v2_dump_write_ring(const char* reason) {
    fprintf(stderr, "===== V2 WRITE RING DUMP (reason=%s) =====\n", reason);
    int start = v2_write_ring_head;
    for (int n = 0; n < V2_WRITE_RING_SIZE; n++) {
        int i = (start + n) % V2_WRITE_RING_SIZE;
        if (v2_write_ring[i].src_label == nullptr) continue;
        fprintf(stderr, "  [%s f=%u t=%ums] ds:0x%04X %04X->%04X [%s]\n",
            v2_write_ring[i].is_shadow ? "SHAD" : "REAL",
            v2_write_ring[i].frame, v2_write_ring[i].time_ms,
            v2_write_ring[i].addr, v2_write_ring[i].old_val, v2_write_ring[i].new_val,
            v2_write_ring[i].src_label);
    }
    fprintf(stderr, "===== END V2 WRITE RING DUMP =====\n");
    fflush(stderr);
}

// ============================================================================
// HW watchpoint via perf_event_open — catches ALL writes including memset/spillover
// Linux-only: requires perf_event_open syscall + linux/perf_event ABI. On other
// platforms (Windows mingw cross-build) the v2_hw_wp_* entry points become
// no-op stubs so callers in vikings.exe_seg000.cpp / seg003.cpp still link.
// ============================================================================
#ifdef __linux__
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <linux/perf_event.h>
#include <linux/hw_breakpoint.h>

static int v2_hw_wp_fd = -1;
static struct perf_event_mmap_page* v2_hw_wp_mmap = nullptr;
static uint8_t* v2_hw_wp_ring = nullptr; // ring buffer data starts after mmap page
static const char* v2_hw_wp_label = "";
static uint8_t* v2_hw_wp_ptr = nullptr;
static size_t v2_hw_wp_ring_size = 0;

// Arm watchpoint on any byte. Uses mmap ring buffer for samples with real IP.
void v2_hw_wp_arm(uint8_t* ptr, const char* label) {
    if (v2_hw_wp_fd >= 0) {
        if (v2_hw_wp_mmap) munmap(v2_hw_wp_mmap, (1 + 4) * 4096);
        close(v2_hw_wp_fd);
        v2_hw_wp_fd = -1;
        v2_hw_wp_mmap = nullptr;
    }
    if (!ptr) return;

    v2_hw_wp_ptr = ptr;
    v2_hw_wp_label = label;

    struct perf_event_attr pe = {};
    pe.type = PERF_TYPE_BREAKPOINT;
    pe.size = sizeof(pe);
    pe.bp_type = HW_BREAKPOINT_W;
    pe.bp_addr = (unsigned long)ptr;
    pe.bp_len = HW_BREAKPOINT_LEN_1;
    pe.disabled = 0;
    pe.sample_period = 1;
    pe.sample_type = PERF_SAMPLE_IP | PERF_SAMPLE_TID | PERF_SAMPLE_ADDR;
    pe.wakeup_events = 1;

    v2_hw_wp_fd = syscall(__NR_perf_event_open, &pe, 0, -1, -1, 0);
    if (v2_hw_wp_fd < 0) { perror("HW-WP: perf_event_open"); return; }

    // mmap ring buffer: 1 metadata page + 4 data pages (must match munmap size)
    size_t mmap_size = (1 + 4) * 4096;
    void* mm = mmap(NULL, mmap_size,
                    PROT_READ | PROT_WRITE, MAP_SHARED, v2_hw_wp_fd, 0);
    if (mm == MAP_FAILED) { perror("HW-WP: mmap"); close(v2_hw_wp_fd); v2_hw_wp_fd = -1; return; }

    v2_hw_wp_mmap = (struct perf_event_mmap_page*)mm;
    v2_hw_wp_ring = (uint8_t*)mm + v2_hw_wp_mmap->data_offset;
    v2_hw_wp_ring_size = v2_hw_wp_mmap->data_size;

    ioctl(v2_hw_wp_fd, PERF_EVENT_IOC_ENABLE, 0);
    fprintf(stderr, "HW-WP: armed on %s (addr=%p) mmap ring=%zuB\n", label, ptr, v2_hw_wp_ring_size);
}

// Drain ring buffer — call periodically to read samples with IP + callchain
void v2_hw_wp_drain() {
    if (!v2_hw_wp_mmap || v2_hw_wp_fd < 0) return;
    static int total_samples = 0;
    static bool wp_disabled = false;
    static int call_count = 0;
    static uint8_t last_val = 0;
    if (wp_disabled) return;
    call_count++;

    // Peek: if the watched byte ever changes value, writes ARE happening.
    if (v2_hw_wp_ptr) {
        uint8_t cur = *(volatile uint8_t*)v2_hw_wp_ptr;
        uint8_t shadow_cur = v2_vm_shadow_gs_tiledata[0x3600];
        static uint8_t last_shadow = 0;
        if (cur != last_val || shadow_cur != last_shadow || (call_count % 100) == 1) {
            fprintf(stderr, "HW-WP-PEEK[call=%d]: real=%s=0x%02X (was 0x%02X) shadow_gs[0x3600]=0x%02X (was 0x%02X)\n",
                    call_count, v2_hw_wp_label, cur, last_val, shadow_cur, last_shadow);
            last_val = cur;
            last_shadow = shadow_cur;
        }
    }

    // Memory barrier to see latest data_head
    uint64_t head = __atomic_load_n(&v2_hw_wp_mmap->data_head, __ATOMIC_ACQUIRE);
    uint64_t tail = v2_hw_wp_mmap->data_tail;
    if (head != tail && (call_count % 50) == 1) {
        fprintf(stderr, "HW-WP-RING[call=%d]: head=%lu tail=%lu pending=%lu\n",
                call_count, (unsigned long)head, (unsigned long)tail,
                (unsigned long)(head - tail));
    }

    // Modular byte reader — record fields may straddle the ring wrap point.
    auto read_modular = [&](uint64_t& p, void* dst, size_t n) {
        uint8_t* d = (uint8_t*)dst;
        for (size_t i = 0; i < n; i++) {
            d[i] = v2_hw_wp_ring[(p + i) % v2_hw_wp_ring_size];
        }
        p = (p + n) % v2_hw_wp_ring_size;
    };

    while (tail < head && total_samples < 2000000) {
        uint64_t off = tail % v2_hw_wp_ring_size;
        struct perf_event_header hdr;
        uint64_t hp = off;
        read_modular(hp, &hdr, sizeof(hdr));

        // DIAG: log EVERY record type to see if kernel produces non-SAMPLE
        // records (LOST, MMAP, THROTTLE, etc) that we may be ignoring.
        { static int _rec = 0;
          if (_rec++ < 50)
              fprintf(stderr, "HW-WP-REC[%d]: type=%u size=%u (tail=%lu head=%lu)\n",
                  _rec, hdr.type, hdr.size, (unsigned long)tail, (unsigned long)head);
        }
        // Safety: if size is 0 (corrupted), break to avoid infinite loop
        if (hdr.size == 0) {
            fprintf(stderr, "HW-WP: ABORT — hdr.size=0 (type=%u tail=%lu head=%lu)\n",
                hdr.type, (unsigned long)tail, (unsigned long)head);
            break;
        }

        if (hdr.type == PERF_RECORD_SAMPLE) {
            // Layout (sample_type = IP | ADDR, in canonical order):
            //   u64 ip; u64 addr;
            uint64_t p = (off + sizeof(hdr)) % v2_hw_wp_ring_size;
            uint64_t ip = 0, addr = 0;
            uint32_t spid = 0, stid = 0;
            read_modular(p, &ip, sizeof(ip));
            read_modular(p, &spid, sizeof(spid));   // PERF_SAMPLE_TID: pid,tid
            read_modular(p, &stid, sizeof(stid));
            read_modular(p, &addr, sizeof(addr));

            total_samples++;
            uint8_t val = v2_hw_wp_ptr ? *v2_hw_wp_ptr : 0;
            // IP-4 = the actual store instruction on aarch64 (PC has advanced past it)
            uint64_t store_ip = ip - 4;
            // dedupe: print each unique store IP once (per-frame stamp) — the
            // sampler then survives to late-run writers without flooding.
            static uint64_t seen_ip[64]; static long seen_n[64]; static int seen_cnt = 0;
            int _si = -1;
            for (int _k = 0; _k < seen_cnt; _k++) if (seen_ip[_k] == store_ip) { _si = _k; break; }
            static int _vb = -1;
            if (_vb < 0) _vb = getenv("V2_WP_VERBOSE") ? 1 : 0;
            if (_vb) {
                // v2_dbg_pre_vm_iter: engine/loop.h
                fprintf(stderr, "HW-WP-S[f%d]: %s = 0x%02X  store=0x%lX tid=%u\n",
                    v2_dbg_pre_vm_iter, v2_hw_wp_label, val,
                    (unsigned long)store_ip, stid);
            }
            if (_si >= 0) { seen_n[_si]++; }
            else if (seen_cnt < 64) {
                seen_ip[seen_cnt] = store_ip; seen_n[seen_cnt] = 1; seen_cnt++;
                // v2_dbg_pre_vm_iter: engine/loop.h
                fprintf(stderr, "HW-WP-NEWIP[f%d]: %s = 0x%02X  store=0x%lX tid=%u\n",
                    v2_dbg_pre_vm_iter, v2_hw_wp_label, val,
                    (unsigned long)store_ip, stid);
            }
            (void)addr;

            // Disable after 200 samples (safety) — enough to capture writers between
            // a few frame transitions without flooding stderr.
            if (total_samples >= 2000000) {
                ioctl(v2_hw_wp_fd, PERF_EVENT_IOC_DISABLE, 0);
                wp_disabled = true;
                fprintf(stderr, "HW-WP: DISABLED after %d samples (val=0x%02X)\n", total_samples, val);
            }
        }
        tail += hdr.size;
    }
    __atomic_store_n(&v2_hw_wp_mmap->data_tail, tail, __ATOMIC_RELEASE);
}

// stage-4 writer hunt: V2_WP_SHADOW_EARLY=<hex> arms BEFORE main() — catches
// init-time writers that run before the first frame_begin arm point.
__attribute__((constructor)) static void v2_hw_wp_early_arm() {
    const char* e = getenv("V2_WP_SHADOW_EARLY");
    if (e && *e) {
        unsigned off = (unsigned)strtoul(e, nullptr, 16) & 0xFFFF;
        static char lbl[40];
        snprintf(lbl, sizeof(lbl), "shadow-early:0x%04X", off);
        v2_hw_wp_arm(v2_vm_shadow_ds + off, lbl);
    }
    // member-side hunt: watch a carrier byte instead of the image byte.
    const char* em = getenv("V2_WP_MEMBER_RT0354");
    if (em && *em)
        v2_hw_wp_arm((uint8_t*)&g_gs_evac.rt_0354[2], "member:rt_0354[2]");
}

// Convenience: arm on shadow DS offset
void v2_hw_wp_arm_ds(uint16_t offset) {
    static char label[64];
    snprintf(label, sizeof(label), "shadow:0x%04X", offset);
    v2_hw_wp_arm(v2_vm_shadow_ds + offset, label);
}

#else  // !__linux__ — no-op stubs for non-Linux platforms (e.g. mingw Windows build)
void v2_hw_wp_arm(uint8_t* /*ptr*/, const char* /*label*/) {}
void v2_hw_wp_drain() {}
void v2_hw_wp_arm_ds(uint16_t /*offset*/) {}
#endif  // __linux__

// Stage 5.0 trace channel body (shared by both readers and the 5.2 asset
// path): V2_CHUNK_TRACE=<path> appends id, dest class+offset, size, caller.
void v2_chunk_trace_note(char kind, uint16_t chunk_id,
                                const uint8_t* dest, uint32_t size,
                                void* ra) {
    static FILE* _ct = nullptr; static int _cts = -1;
    if (_cts < 0) { const char* e = getenv("V2_CHUNK_TRACE");
        _cts = (e && *e) ? 1 : 0; if (_cts) _ct = fopen(e, "a"); }
    if (!_cts || !_ct) return;
    const char* cls = "ext"; long off = -1;
    if (v2_gs_evac_canonical && dest >= v2_gs_evac_canonical && dest < v2_gs_evac_canonical + 0x10000)
        { cls = "ds"; off = dest - v2_gs_evac_canonical; }
    else if (dest >= v2_sprite_shadow && dest < v2_sprite_shadow + V2_SPRITE_SHADOW_SIZE)
        { cls = "sprite"; off = dest - v2_sprite_shadow; }
    else if (dest >= v2_vm_shadow_chunk && dest < v2_vm_shadow_chunk + V2_CHUNK_SHADOW_SIZE)
        { cls = "chunk"; off = dest - v2_vm_shadow_chunk; }
    else if (dest >= v2_vm_shadow_animdata && dest < v2_vm_shadow_animdata + V2_ANIMDATA_SHADOW_SIZE)
        { cls = "animdata"; off = dest - v2_vm_shadow_animdata; }
    else if (dest >= v2_vm_shadow_sound && dest < v2_vm_shadow_sound + V2_SOUND_SHADOW_SIZE)
        { cls = "sound"; off = dest - v2_vm_shadow_sound; }
    else if (dest >= v2_vm_shadow_tilegfx && dest < v2_vm_shadow_tilegfx + V2_TILEGFX_SHADOW_SIZE)
        { cls = "tilegfx"; off = dest - v2_vm_shadow_tilegfx; }
    else if (dest >= v2_vm_shadow_tilemap && dest < v2_vm_shadow_tilemap + V2_TILEMAP_SHADOW_SIZE)
        { cls = "tilemap"; off = dest - v2_vm_shadow_tilemap; }
    else if (dest >= v2_vm_shadow_gs && dest < v2_vm_shadow_gs + V2_GS_SHADOW_SIZE)
        { cls = "gsmask"; off = dest - v2_vm_shadow_gs; }
    else if (dest >= v2_vm_shadow_gs_tiledata && dest < v2_vm_shadow_gs_tiledata + V2_GS_TILEDATA_SIZE)
        { cls = "gstiledata"; off = dest - v2_vm_shadow_gs_tiledata; }
    fprintf(_ct, "%c %04X %s %ld %u %p\n", kind, chunk_id, cls, off, size, ra);
    fflush(_ct);
}

// sub_1DE05 (seg003 38048-38217): erase moved sprites, then redraw dirty
// background tiles.
//
// Pass 1 (orig 38051-38086) — for every object slot with a pending redraw
//   count [slot+OBJ_DIRTY_CNT]: decrement it, restore the background rect at
//   the sprite's OLD position (orig sub_1CD7D with bp=5 for large sprites,
//   sub_1CD7B → bp=size for small), then latch CUR sprite position → OLD.
//
// Pass 2 (orig 38087-38214) — scan the visible 0x2B×0x19 window of the fs
//   tile-dirty map: each run of consecutive tiles with bit0 set gets bit1
//   cleared and its pixel span (2 bytes/tile × 8 rows, pitch 0x56) copied
//   from the BG page to the DRAW page (orig: 8× REP MOVSB at A000; here:
//   v2_vga_copy_span into shadow VGA at the exact orig addresses). On a wide
//   level the window has the view's columns (engine/camera.h v2_erase_cols); the
//   VGA copy keeps to the page's 0x2B, the page-list copy takes the span.
//
// Exact replica of the orig DS/fs side effects; VGA OUTs commented in place.
// debug (v2_render_funcs.h V2_PAGELIST_TRACE): the traced slot's DS fields as a pass mirror sees them
void v2_pl_trace_ds(const char* where, const uint8_t* s, int slot) {
    if (!v2_pl_trace_on(slot)) return;
    fprintf(stderr, "V2-PL f%d %s slot=%02X 114D=%02X 114E=%02X fl=%04X cur=(%d,%d) old=(%d,%d) off=%04X force=%02X pages=%02X/%02X/%02X\n",
            v2_dbg_pre_vm_iter, where, slot, s[slot + OBJ_DIRTY_MODE], s[slot + OBJ_DIRTY_CNT],
            *(const uint16_t*)(s + slot + OBJ_SPRITE_FLAGS),
            *(const int16_t*)(s + slot + OBJ_SPRITE_CUR_X), *(const int16_t*)(s + slot + OBJ_SPRITE_CUR_Y),
            *(const int16_t*)(s + slot + OBJ_SPRITE_OLD_X), *(const int16_t*)(s + slot + OBJ_SPRITE_OLD_Y),
            *(const uint16_t*)(s + slot + OBJ_SPRITE_OFF), s[0x9568],
            *(const uint16_t*)(s + 0x92F7), *(const uint16_t*)(s + 0x92F9), *(const uint16_t*)(s + 0x92FB));
}

// Content diagnostics (the static judge is tools/assets/content_check.py, the dynamic one
// tests/content_smoke.sh): the two resource lookups a level's own data can leave unresolved
// — the sprite bank of a class's template record (sub_12f82 under sub_13e52: the object never
// spawns) and the anim chunk of an anim command [23] (loc_1356e: the object takes entry 0's
// sprites). Each (kind, level, class, chunk) is reported once per run, on stderr, in every
// build; the original's own levels raise no V2-SPAWN-FAIL and only the few dormant
// V2-ANIM-RES-MISS the judge lists, so any other line is a defect of the content.
void v2_content_miss_report(const char* kind, uint8_t* s, uint16_t cls, uint16_t chunk, uint16_t spawn_idx) {
    struct Seen { const char* kind; uint16_t level, cls, chunk; };
    static Seen seen[256];
    static int n_seen = 0;
    uint16_t level = v2gs(s).level();
    for (int i = 0; i < n_seen; i++)
        if (strcmp(seen[i].kind, kind) == 0 && seen[i].level == level && seen[i].cls == cls && seen[i].chunk == chunk)
            return;
    if (n_seen < 256) seen[n_seen++] = Seen{kind, level, cls, chunk};
    if (spawn_idx != 0xFFFF)
        fprintf(stderr, "%s level=%u class=%02X chunk=%03X spawn=%u (f%d)\n", kind, (unsigned)level, cls, chunk,
                (unsigned)spawn_idx, v2_dbg_pre_vm_iter);
    else
        fprintf(stderr, "%s level=%u class=%02X chunk=%03X (f%d)\n", kind, (unsigned)level, cls, chunk, v2_dbg_pre_vm_iter);
}

// #32 flip-ring: in-memory trace of page flips (tag 1) and sub_10130 entries
// (tag 2). Dumped from headless_check_exit — printf probes shift the count.
struct V2FlipRingE { uint8_t tag; uint16_t frame, a39c, lv; void* caller; };
static V2FlipRingE v2_flipring[8192];
static int v2_flipring_n = 0;
void v2_flipring_push(uint8_t tag, uint16_t frame,
                      uint16_t a39c, uint16_t lv, void* caller) {
    if (v2_flipring_n < 8192)
        v2_flipring[v2_flipring_n++] = { tag, frame, a39c, lv, caller };
}
void v2_flipring_dump(void) {
    // Always leave the last run's trace on disk (#32 trap, user decision):
    // an anomalous flip count can then be diffed against a good-run file
    // without having had to enable anything in advance.
    if (FILE* f = fopen("/tmp/v2_flipring_last.txt", "w")) {
        for (int i = 0; i < v2_flipring_n; i++) {
            const V2FlipRingE& e = v2_flipring[i];
            fprintf(f, "RING[%d] %s f=%u a39c=%04X lv=%04X ra=%p\n", i,
                    e.tag == 1 ? "FLIP" : "WAIT", e.frame, e.a39c, e.lv, e.caller);
        }
        fprintf(f, "RING-TOTAL=%d\n", v2_flipring_n);
        fclose(f);
        fprintf(stderr, "V2-FLIPRING: %d entries -> /tmp/v2_flipring_last.txt\n",
                v2_flipring_n);
    }
    if (getenv("V2_FLIPRING")) {
        for (int i = 0; i < v2_flipring_n; i++) {
            const V2FlipRingE& e = v2_flipring[i];
            fprintf(stderr, "RING[%d] %s f=%u a39c=%04X lv=%04X ra=%p\n", i,
                    e.tag == 1 ? "FLIP" : "WAIT", e.frame, e.a39c, e.lv, e.caller);
        }
        fprintf(stderr, "RING-TOTAL=%d\n", v2_flipring_n);
    }
}

// Content diagnostics, the dynamic half (tests/content_smoke.sh; the static judge is
// tools/assets/content_check.py): V2_SPAWN_SWEEP=1 spawns every entry of the level's spawn
// table once, one entry per frame, SWEEP_SETTLE frames after each new world (engine/loop.h
// v2_world_gen). An entry goes through the game's own path — sub_13ae0 under a spawn window
// ds:34..3A closed on that entry, [42] = FFFF as loc_13a94 holds it — so a sprite bank the
// level does not load prints V2-SPAWN-FAIL from sub_13e52, and an anim chunk it does not load
// V2-ANIM-RES-MISS from the object's first anim step, which runs in this frame's VM. An
// object this sweep created (not one the level had spawned itself) is despawned at the next
// frame's tick through sub_13c93, as op 0x10 does it, so the 20-slot table stays free for the
// next entry; the window words, ds:32 and ds:42 are restored around both calls. A full table
// defers the entry to the next frame (SWEEP_RETRY frames, then it counts as failed), the
// kill-bit gate (sub_13d30) counts it as denied; nothing moves while ds:32F (the transition)
// is set. The sweep ends with a V2-SWEEP done line; an entry that spawned nothing gets its
// own line.
void v2_content_sweep_tick(uint8_t* s) {
    static int sweep = -1;
    if (sweep < 0) { const char* e = getenv("V2_SPAWN_SWEEP"); sweep = (e && *e) ? atoi(e) : 0; }
    if (sweep <= 0) return;
    enum { SWEEP_SETTLE = 60, SWEEP_RETRY = 300 };
    static uint32_t gen = 0;
    static int settle = 0, idx = -1, retry = 0, n_spawned = 0, n_denied = 0, n_failed = 0;
    static int mine_slot = -1, mine_idx = -1;
    if (gen != v2_world_gen) {
        gen = v2_world_gen; settle = SWEEP_SETTLE; idx = 0; retry = 0;
        n_spawned = n_denied = n_failed = 0; mine_slot = mine_idx = -1;
    }
    if (settle > 0) { settle--; return; }
    if (idx < 0 || v2gs(s).transition() != 0) return;
    // the previous frame's object of this sweep, when its first tick left it alive
    if (mine_slot >= 0) {
        if (*(uint16_t*)(s + (uint16_t)mine_slot + OBJ_CODE_SEG) != 0 &&
            *(uint16_t*)(s + (uint16_t)mine_slot + OBJ_ANIM_SUB) == (uint16_t)mine_idx) {
            uint16_t save_32 = v2gs(s).mode_word(), save_34 = v2gs(s).scratch_34(), save_36 = v2gs(s).scratch_36(),
                     save_38 = v2gs(s).scratch_38(), save_3a = v2gs(s).scratch_3a(), save_42 = v2gs(s).cur_obj();
            V2VM vm{};
            vm.ds = s; vm.shadow = s; vm.obj = (uint16_t)mine_slot;
            v2_despawn_13c93(vm, (uint16_t)mine_slot);
            v2gs(s).cur_obj(save_42); v2gs(s).scratch_3a(save_3a); v2gs(s).scratch_38(save_38);
            v2gs(s).scratch_36(save_36); v2gs(s).scratch_34(save_34); v2gs(s).mode_word(save_32);
        }
        mine_slot = mine_idx = -1;
    }
    uint16_t off = (uint16_t)(idx * 0x0E);
    uint16_t sx = *(uint16_t*)(s + (uint16_t)(DS_SPAWN_TABLE + off));
    if (sx == 0xFFFF) {
        fprintf(stderr, "V2-SWEEP: level=%u done entries=%d spawned=%d denied=%d failed=%d (f%d)\n",
                (unsigned)v2gs(s).level(), idx, n_spawned, n_denied, n_failed, v2_dbg_pre_vm_iter);
        idx = -1;
        return;
    }
    uint16_t sy = *(uint16_t*)(s + (uint16_t)(DS_SPAWN_TABLE + off + 2));
    uint16_t hw = *(uint16_t*)(s + (uint16_t)(DS_SPAWN_TABLE + off + 4));
    uint16_t hh = *(uint16_t*)(s + (uint16_t)(DS_SPAWN_TABLE + off + 6));
    uint16_t cls = *(uint16_t*)(s + (uint16_t)(DS_SPAWN_TABLE + off + 8));
    bool pre_live = false;   // the level spawned this entry itself (sub_13ae0's own dedup would refuse it)
    for (uint16_t si = 0; (int16_t)si < (int16_t)v2gs(s).obj_count(); si += 2)
        if (*(uint16_t*)(s + si + OBJ_CODE_SEG) != 0 && *(uint16_t*)(s + si + OBJ_ANIM_SUB) == (uint16_t)idx) { pre_live = true; break; }
    bool denied = !pre_live && v2_spawn_gate_13d30(s, (uint16_t)idx);
    bool full = !pre_live && !denied && v2_spawn_slot_13d52(s) < 0;
    if (full && retry < SWEEP_RETRY) { retry++; return; }
    int slot = -1;
    if (!pre_live && !denied && !full) {
        uint16_t save_32 = v2gs(s).mode_word(), save_34 = v2gs(s).scratch_34(), save_36 = v2gs(s).scratch_36(),
                 save_38 = v2gs(s).scratch_38(), save_3a = v2gs(s).scratch_3a(), save_42 = v2gs(s).cur_obj();
        v2gs(s).scratch_34((uint16_t)(sx + hw)); v2gs(s).scratch_36((uint16_t)(sx - hw + 1));   // sub_13ae0's four compares pass exactly this box
        v2gs(s).scratch_38((uint16_t)(sy + hh)); v2gs(s).scratch_3a((uint16_t)(sy - hh + 1));
        v2gs(s).cur_obj(0xFFFF);
        v2_spawn_visible_entry_13ae0(s, (uint16_t)idx, off);
        v2gs(s).cur_obj(save_42); v2gs(s).scratch_3a(save_3a); v2gs(s).scratch_38(save_38);
        v2gs(s).scratch_36(save_36); v2gs(s).scratch_34(save_34); v2gs(s).mode_word(save_32);
        for (uint16_t si = 0; (int16_t)si < (int16_t)v2gs(s).obj_count(); si += 2)
            if (*(uint16_t*)(s + si + OBJ_CODE_SEG) != 0 && *(uint16_t*)(s + si + OBJ_ANIM_SUB) == (uint16_t)idx) { slot = si; break; }
    }
    if (pre_live || slot >= 0) n_spawned++;
    else if (denied) n_denied++;
    else {
        n_failed++;
        fprintf(stderr, "V2-SWEEP: level=%u entry=%d class=%02X at (%d,%d) not spawned (%s) (f%d)\n",
                (unsigned)v2gs(s).level(), idx, cls, (int16_t)sx, (int16_t)sy,
                full ? "table full" : "template init failed", v2_dbg_pre_vm_iter);
    }
    if (slot >= 0) { mine_slot = slot; mine_idx = idx; }
    idx++; retry = 0;
}

// #88 forensics (V2_CMDQ_LOG=1): every cmd-queue enqueue in BOTH worlds is
// logged (world tag, cmd type, wr offset before, wr step) — the divergence
// repro shows one world enqueuing a 0x24-byte batch on the split frame while
// the other enqueues nothing; this locates the writing op/site exactly.
void v2_cmdq_log(const char* world, int cmd, uint16_t wr_before, int step) {
    static int _cq = -1;
    if (_cq < 0) _cq = getenv("V2_CMDQ_LOG") ? 1 : 0;
    if (_cq) {
        // v2_dbg_pre_vm_iter: engine/loop.h
        fprintf(stderr, "CMDQ-%s[f%d]: cmd=%d wr=%04X+=%d\n",
                world, v2_dbg_pre_vm_iter, cmd, wr_before, step);
    }
}
// orig-side entry (called from the seg000 ADD word_2A66F sites).
void v2_cmdq_log_orig(int cmd, uint16_t wr_before, int step) {
    v2_cmdq_log("orig", cmd, wr_before, step);
}

// Stage-1 anim-VM ground truth (V2_ANIM_DUMP=<file>): unique
// (template, bx_before, cmd, bx_after) rows — bx_before is the position
// AFTER the command byte. The anim commands have runtime-dependent
// operand lengths (per-sub-sprite loops), so the live stream IS the
// length oracle for the anim disassembler. Called from BOTH executors.
void v2_animdump_note(uint8_t* shadow, uint16_t bx_before,
                             uint8_t cmd, uint16_t bx_after) {
    static int _ad = -1;
    static const char* _af = nullptr;
    if (_ad < 0) { _af = getenv("V2_ANIM_DUMP"); _ad = _af ? 1 : 0; }
    if (!_ad) return;
    static std::set<uint64_t> _aseen;
    static int _adirty = 0;
    uint16_t tmpl = v2gs(shadow).template_chunk();
    uint64_t key = ((uint64_t)tmpl << 40) |
                   ((uint64_t)bx_before << 24) |
                   ((uint64_t)cmd << 16) | bx_after;
    if (_aseen.insert(key).second) _adirty++;
    if (_adirty >= 32) {
        _adirty = 0;
        FILE* f = fopen(_af, "w");
        if (f) {
            for (uint64_t k : _aseen)
                fprintf(f, "%04X %04X %02X %04X\n",
                        (unsigned)(k >> 40),
                        (unsigned)((k >> 24) & 0xFFFF),
                        (unsigned)((k >> 16) & 0xFF),
                        (unsigned)(k & 0xFFFF));
            fclose(f);
        }
    }
}
// Stage-1 disassembler ground truth (V2_PC_DUMP=<file>): unique
// (template_chunk, pc, opcode) triples actually executed — the static
// walker is validated against this live stream. Called from BOTH
// executors (interpreter loop and the gencode G_PRE macro).
void v2_pcdump_note(uint8_t* shadow, uint16_t pc_before, uint8_t opcode) {
    static int _pd = -1;
    static const char* _pf = nullptr;
    if (_pd < 0) { _pf = getenv("V2_PC_DUMP"); _pd = _pf ? 1 : 0; }
    if (!_pd) return;
    static std::set<uint64_t> _seen;
    static int _dirty = 0;
    uint16_t tmpl = v2gs(shadow).template_chunk();
    uint64_t key = ((uint64_t)tmpl << 32) | ((uint32_t)pc_before << 8) | opcode;
    if (_seen.insert(key).second) _dirty++;
    if (_dirty >= 32) {
        _dirty = 0;
        FILE* f = fopen(_pf, "w");
        if (f) {
            for (uint64_t k : _seen)
                fprintf(f, "%04X %04X %02X\n",
                        (unsigned)(k >> 32), (unsigned)((k >> 8) & 0xFFFF),
                        (unsigned)(k & 0xFF));
            fclose(f);
        }
    }
}

[[maybe_unused]] static void v2_check_117D(const char* where, uint8_t* s, uint8_t* r) {
    uint8_t sv = v2gs(s).render_117d_lobref(), rv = r ? r[0x117D] : sv;
    if (sv != rv) fprintf(stderr, "V2-117D[%s]: shadow=%02X real=%02X\n", where, sv, rv);
}
// DIAG: polling watch for ds:0x302 divergence. Call from any phase to log
// changes in real_ds[0x302] or shadow_ds[0x302]. Helper for hunting writer.
void v2_watch_302(const char* tag) {
    // v2_dbg_pre_vm_iter: engine/loop.h
    static uint16_t prev_r = 0xDEAD, prev_s = 0xDEAD;
    static bool hw_armed = false;
    uint16_t r302 = 0xDEAD, s302 = v2gs(v2_vm_shadow_ds).music_mute();
    if (v2_vm_real_ds_ptr) {
        r302 = *(uint16_t*)(v2_vm_real_ds_ptr + DS_MUSIC_MUTE);
        // Arm HW watchpoint on real_ds[0x302] LOW BYTE IMMEDIATELY at first call.
        // Lowered from threshold 170 — divergence may happen any frame after
        // ALT+M XOR, captured by HW WP samples (IP + callchain).
        if (!hw_armed) {
            hw_armed = true;
            v2_hw_wp_arm(v2_vm_real_ds_ptr + 0x302, "real_ds[DS_MUSIC_MUTE]");
        }
    }
    if (r302 != prev_r || s302 != prev_s) {
        fprintf(stderr, "WATCH-302[f%d %s]: real %04X→%04X  shadow %04X→%04X%s\n",
            v2_dbg_pre_vm_iter, tag, prev_r, r302, prev_s, s302,
            (r302 != s302) ? "  *** DIVERGE ***" : "");
        prev_r = r302; prev_s = s302;
    }
    // Drain HW watchpoint samples (logs IP + callchain of every write).
    v2_hw_wp_drain();
}


// Debug: write the frame the DISPLAY shows (176 viewport rows from
// v2_render_buf + the 24-row split band from v2_hud_buf; a full-screen LVX
// scene shows map rows 176..199 instead) as a PPM. Shared by V2_LADDER_SNAP
// (per-frame list) and V2_SNAP_WAIT (inside the dialog/viking-switch wait,
// where the per-frame counter stands still). Returns true when written.
bool v2_dbg_dump_frame_ppm(const char* fn) {
    FILE* f = fopen(fn, "wb");
    if (!f) return false;
    // UX stage 9: the dump follows the view — 176 map rows + the HUD band on a
    // canonical level (200 rows), 200 map rows on an LVX scene, 224 on an
    // LVX_TALL224 level (no HUD band on either)
    const int view = v2_view_rows();
    const int rows = view > 200 ? view : 200;
    // UX stage 9, step 4: the frame is v2_fbw px wide and that IS its pitch
    // (320 .. V2_FB_MAX_W; the tile path sets it on this thread); the 320-px
    // HUD band sits centred on a wide frame like the presenter paints it
    const int W = v2_fbw;
    const int x0 = (W - 320) / 2;
    fprintf(f, "P6\n%d %d\n255\n", W, rows);
    const int fs = view > 176;
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < W; x++) {
            uint8_t c = 0;
            if (y < 176 || fs) c = v2_render_buf[y * W + x];
            else if (x >= x0 && x < x0 + 320) c = v2_hud_buf[(y - 176) * 320 + (x - x0)];
            fputc(v2_dac_shadow[c*3+0] << 2, f);
            fputc(v2_dac_shadow[c*3+1] << 2, f);
            fputc(v2_dac_shadow[c*3+2] << 2, f);
        }
    fclose(f);
    return true;
}
