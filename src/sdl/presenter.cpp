#include "v2_midi.h"   // UX stage 11: V2_MIDI_DUMP is written before the _exit paths
#include "app/log.h"
#include "third_party/xbrz/xbrz.h"   // UX stage 11 tail: FILTER < XBRZ >
extern "C" { void hqxInit(void); void hq2x_32(const uint32_t*, uint32_t*, int, int); void hq3x_32(const uint32_t*, uint32_t*, int, int); void hq4x_32(const uint32_t*, uint32_t*, int, int); }   // third_party/hqx: FILTER < HQX >
#include <thread>
#include <vector>
#include <SDL2/SDL.h>
#include "v2_timing.h"
#include <thread>
#include <vector>
#include <cstring>
#include <atomic>
#include <cassert>
#include <cstdio>
#include "v2_input_recorder.h"
#include "v2_keymap.h"
#include "v2_coop.h"          // UX stage 8: co-op key sets and game controllers
#include "v2_net.h"           // UX stage 8 step 3: the lockstep captures the keys instead
#include <string>
#include <unordered_map>
#include "app/ui_text.h"      // the overlay's 5x7 font, reused for the on-screen control labels
#include <unistd.h>  // _exit

// ============================================================================
// Второе окно для тестирования новой реализации рендера
// API дублирует render.cpp с суффиксом _v2
// ============================================================================

const int SCREEN_SCALE_V2 = 2;
bool v2_present_vsync = false;   // UX stage 9: SDL_RenderPresent blocks on the display refresh

// ============================================================================
// UX stage 9 rework (2026-09-11): the game's vsync IS the display's vsync.
// The DOS game paces itself on the VGA vertical retrace (sub_10130 polls it,
// three waits per game frame at the 60 Hz of Mode X) and moves the camera and
// the sprites on EVERY retrace: the three sub-frames of a game frame (render1
// / render2 / render3) hold different positions — a DOSBox capture and the
// flip log agree, 1..3 px per 60 Hz frame. Pacing those waits with a 16 ms
// timer while the presenter ran on the display's own refresh (16.67 ms) made
// the two clocks beat: every ~0.9 s a sub-frame was shown twice and another
// dropped. The tick-to-tick interpolation of stage 9 hid that hitch but threw
// the original's sub-frame positions away (a game frame of latency and a
// rounding shimmer on top). Now the presenter hands the game a "vsync" after
// each present, on the 60 Hz schedule of the display's refreshes (60 Hz: every
// one, 120: every other, 144: two-three-two-...), the game's wait loop blocks
// on it (v2_tick_sleep -> v2_vsync_wait_game), and the presenter latches the
// game's newest flip as late as it can before its next present — one refresh
// of latency, like the VGA page flip. Without a real vsync (V2_NO_PRESENT_VSYNC,
// a compositor that does not block, SDL's dummy driver) the game keeps a 60.0
// Hz timer of its own and the presenter its 15 ms sleep, as before.
// ============================================================================
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <cmath>
#include "v2_stats.h"
#include "v2_ui.h"                     // the PACING option (v2_options)
#include "render.h"
#include "frame_callback.h"
#include "v2_main.h"
#include "v2_render_funcs.h"
#include "compose.h"
#include "debug/vars.h"
#include "engine/engine.h"
#include "engine/loop.h"
V2Stats v2_stats;                      // the STATS overlay's figures (v2_stats.h)
std::atomic<uint64_t> v2_tick_wait_ticks{0};   // v2_timing.h: the game thread's time inside its vsync waits
namespace {
std::mutex g_vs_mx; std::condition_variable g_vs_cv;
uint64_t g_vs_game_seq = 0;            // game vsyncs fired (under g_vs_mx)
double   g_vs_acc = 0.0;               // the 60 Hz schedule's phase, in refreshes
double   g_display_hz = 0.0;           // the mode of the window's display (0 = unknown)
double   g_present_ema_ms = 0.0;       // the measured interval between presents
uint64_t g_present_last = 0;           // SDL_GetPerformanceCounter at the last present
unsigned g_present_n = 0;              // presents measured so far (the lock waits for the interval to settle)
const unsigned VS_WARMUP = 32;         // presents before the lock may engage (~0.5 s at 60 Hz)
std::atomic<bool> g_vs_locked{false};  // present blocks on a plausible refresh: the game waits on it
std::atomic<int>  g_vs_hz_x100{0};     // the effective refresh x 100 (menu, SMOOTH AUTO)
// The refresh measured over a long window (2026-09-15): the mode's rate from SDL is a whole number
// (60 for a 59.94 Hz panel) and the 10-present average above is too noisy for a tenth of a per
// cent — so the period is estimated as sum(dt) / sum(n) over the presents seen, n = the whole
// refreshes an interval spans (a present that missed one counts as two: the grid is unhurt; a
// stall of more than three is left out), halved past 4096 refreshes so a slow drift still
// registers, reset when the display mode changes. Trusted from 256 refreshes (~4 s at 60 Hz).
double   g_meas_sum_ms = 0.0;          // sum of the intervals taken
unsigned g_meas_n = 0;                 // refreshes they span
double   g_meas_mode_hz = -1.0;        // the mode the sums belong to
double   g_meas_hz = 0.0;              // the estimate (0 = not settled)
bool     g_meas_said = false;          // the log line printed
const unsigned MEAS_TRUST = 256, MEAS_CAP = 4096;
// the game runs at the display's own rate — one game vsync per k refreshes — when the refresh is
// within RATE_TOL of 60 k (the user's bound: half a per cent of speed, inaudible in the music,
// which ticks on the audio clock anyway); farther off, the 60 Hz schedule on the refreshes
const double RATE_TOL = 0.005;
bool vs_exact_divider(double hz, int* k_out) {
    const int k = (int)(hz / 60.0 + 0.5);
    if (k_out) *k_out = k;
    return k >= 1 && fabs(hz - 60.0 * k) <= RATE_TOL * 60.0 * k;
}
}
namespace {
void v2_vsync_query_display(SDL_Window* w) {
    SDL_DisplayMode m; const int di = w ? SDL_GetWindowDisplayIndex(w) : -1;
    g_display_hz = (di >= 0 && SDL_GetCurrentDisplayMode(di, &m) == 0 && m.refresh_rate > 0) ? (double)m.refresh_rate : 0.0;
}
// presenter thread, right after SDL_RenderPresent returned (= the display's vsync when it blocks)
void v2_vsync_on_present(void) {
    const uint64_t now = SDL_GetPerformanceCounter(); const double freq = (double)SDL_GetPerformanceFrequency();
    if (g_present_last) {
        const double dt = (double)(now - g_present_last) / freq * 1000.0;
        // a stall (the level load, a texture rebuild: several refreshes long) is not an interval
        // sample — with the mode known it is left out, so the average settles on the refresh at once
        const bool stall = g_display_hz > 0.0 && dt > 2.5 * 1000.0 / g_display_hz;
        if (dt > 0.5 && dt < 200.0 && !stall) { g_present_ema_ms = g_present_ema_ms > 0.0 ? g_present_ema_ms * 0.9 + dt * 0.1 : dt; g_present_n++; }
        // STATS: a present that took more than 1.5 refreshes missed one (the lock on)
        if (g_vs_locked.load(std::memory_order_relaxed) && g_present_ema_ms > 0.0 && dt > 1.5 * g_present_ema_ms) v2_stats.present_late.fetch_add(1, std::memory_order_relaxed);
        // the long-window period estimate (the note at the top)
        if (g_meas_mode_hz != g_display_hz) { g_meas_mode_hz = g_display_hz; g_meas_sum_ms = 0.0; g_meas_n = 0; g_meas_hz = 0.0; g_meas_said = false; }
        if (v2_present_vsync && dt > 0.5 && dt < 200.0) {
            const double per = g_meas_n >= 64 ? g_meas_sum_ms / g_meas_n : (g_display_hz > 0.0 ? 1000.0 / g_display_hz : g_present_ema_ms);
            const double q = per > 0.0 ? dt / per : 0.0;
            long n = lround(q);
            // the refreshes an interval spans: a blocking present returns on a refresh, so a real
            // display's intervals sit within a quarter period of a whole number (a missed refresh
            // is two whole ones); an interval that fits no whole number is one present of a
            // timer-made vsync (SDL's software renderer on the dummy driver hands out 25 ms
            // sleeps) and counts as one — there the truth is the plain mean, and counting such an
            // interval as two refreshes read 61.7 Hz for a 60 Hz pacer
            if (fabs(q - (double)n) > 0.25) n = 1;
            if (n >= 1 && n <= 3 && q < 3.5) {
                g_meas_sum_ms += dt; g_meas_n += (unsigned)n;
                if (g_meas_n > MEAS_CAP) { g_meas_sum_ms *= 0.5; g_meas_n /= 2; }
            }
            g_meas_hz = g_meas_n >= MEAS_TRUST ? 1000.0 / (g_meas_sum_ms / g_meas_n) : 0.0;
        }
    }
    v2_stats.measured_hz_x100.store((int)(g_meas_hz * 100.0 + 0.5), std::memory_order_relaxed);
    g_present_last = now;
    v2_stats.present_ms_x100.store((int)(g_present_ema_ms * 100.0 + 0.5), std::memory_order_relaxed);
    // the effective refresh: the mode's rate when the measured interval agrees with it, else the
    // measurement itself — once it has settled (the first presents of a window run long: the
    // level load, the texture creation; an early lock read 20 ms and SMOOTH AUTO took 60 Hz for 48)
    double hz = 0.0;
    if (g_present_n >= VS_WARMUP && g_present_ema_ms > 4.0 && g_present_ema_ms < 40.0) {
        // the mode's rate wins while the measurement is anywhere near it (a loaded machine stretches
        // the intervals; the mode does not change) — the measurement alone when the mode is unknown
        // or plainly different (a compositor presenting at its own rate)
        const double meas = 1000.0 / g_present_ema_ms;
        hz = (g_display_hz > 0.0 && fabs(1000.0 / g_display_hz - g_present_ema_ms) < 0.35 * g_present_ema_ms) ? g_display_hz : meas;
        // the long-window measurement, once settled and near that choice, is the true refresh
        // (59.94 where the mode says 60): the divider and SMOOTH AUTO decide by it
        if (g_meas_hz > 0.0 && fabs(g_meas_hz - hz) < 0.35 * hz) hz = g_meas_hz;
        // debug: V2_VSYNC_HZ=<hz> pins the effective refresh (a stand on a timer-made vsync, whose
        // measured rate falls outside the divider's band, still exercises the exact-divider paths)
        { static double forced = -1.0; if (forced < 0.0) { const char* e = dbg::var("V2_VSYNC_HZ"); forced = (e && *e) ? atof(e) : 0.0; }
          if (forced > 0.0) hz = forced; }
    }
    const bool locked = v2_present_vsync && hz > 0.0;
    if (locked != g_vs_locked.load(std::memory_order_relaxed)) {
        g_vs_locked.store(locked, std::memory_order_release);
        v2_log(Log::Present, "render_v2: vsync lock %s (display mode %.0f Hz, present interval %.2f ms)\n", locked ? "ON" : "OFF", g_display_hz, g_present_ema_ms);
    }
    if (locked && g_meas_hz > 0.0 && !g_meas_said) {
        int k = 0; const bool exact = vs_exact_divider(hz, &k);
        g_meas_said = true;
        if (exact) v2_log(Log::Present, "render_v2: refresh measured %.3f Hz over %u refreshes (mode %.0f Hz): the game runs at the display's rate, one vsync per %d refresh%s (%+.2f %% of 60 Hz)\n",
                           g_meas_hz, g_meas_n, g_display_hz, k, k == 1 ? "" : "es", (hz / k / 60.0 - 1.0) * 100.0);
        else v2_log(Log::Present, "render_v2: refresh measured %.3f Hz over %u refreshes (mode %.0f Hz): no divider within %.1f %% of 60 Hz — the 60 Hz schedule on the refreshes\n",
                     g_meas_hz, g_meas_n, g_display_hz, RATE_TOL * 100.0);
    }
    g_vs_hz_x100.store((int)(hz * 100.0 + 0.5), std::memory_order_relaxed);
    v2_stats.vsync_locked.store(locked ? 1 : 0, std::memory_order_relaxed);
    v2_stats.display_hz_x100.store((int)(hz * 100.0 + 0.5), std::memory_order_relaxed);
    if (!locked) return;
    // the 60 Hz schedule on the refreshes: an exact divider within RATE_TOL of a multiple of 60 (the game at the display's rate), the measured ratio otherwise
    double step = 60.0 / hz;
    { int k = 0; if (vs_exact_divider(hz, &k)) step = 1.0 / k; }
    bool fire = false;
    { std::lock_guard<std::mutex> lk(g_vs_mx);
      g_vs_acc += step;
      if (g_vs_acc >= 1.0 - 1e-9) { g_vs_acc -= 1.0; if (g_vs_acc > 1.0 || g_vs_acc < 0.0) g_vs_acc = 0.0; g_vs_game_seq++; fire = true; } }
    if (fire) g_vs_cv.notify_all();
}
}  // namespace
// game thread (v2_tick_sleep): block until the presenter's next game vsync.
// false = no lock, or the presenter stalled (a hidden window): the caller paces
// itself. A vsync that fired while the game was busy counts (the backlog is
// dropped): the DOS loop sees the retrace flag and goes on, it never catches up.
double v2_vsync_display_hz(void);           // below
std::atomic<uint64_t> v2_vs_last_wake{0};   // v2_timing.h: when the game thread's last vsync wait returned (FRAME DELAY)
std::atomic<uint32_t> v2_vs_pending{0};     // v2_timing.h: waits that found their vsync already fired — the game was late for it
bool v2_vsync_wait_game(void) {
    if (!g_vs_locked.load(std::memory_order_acquire)) return false;
    static uint64_t seen = 0;
    std::unique_lock<std::mutex> lk(g_vs_mx);
    if (g_vs_game_seq > seen) { seen = g_vs_game_seq; v2_vs_pending.fetch_add(1, std::memory_order_relaxed); v2_vs_last_wake.store(SDL_GetPerformanceCounter(), std::memory_order_relaxed); return true; }
    const bool ok = g_vs_cv.wait_for(lk, std::chrono::milliseconds(60), [] { return g_vs_game_seq > seen || need_quit; });
    seen = g_vs_game_seq;
    if (ok) v2_vs_last_wake.store(SDL_GetPerformanceCounter(), std::memory_order_relaxed);
    return ok && !need_quit;
}
// v2_timing.h (FRAME DELAY): the period between the game's vsyncs under the lock — k refreshes
// when the refresh is an exact multiple of 60 within the band, 0 otherwise (the uneven schedule:
// the next game vsync may be two or three refreshes away, no room to plan a delay)
double v2_vsync_game_period_ms(void) {
    if (!g_vs_locked.load(std::memory_order_acquire)) return 0.0;
    const double hz = v2_vsync_display_hz(); int k = 0;
    if (hz <= 0.0 || !vs_exact_divider(hz, &k)) return 0.0;
    return 1000.0 * (double)k / hz;
}
// presenter thread: sleep until shortly before the next refresh, so the snapshot
// that follows holds the flip the game made for it (the compose and the texture
// upload take about a millisecond)
// The margin before the refresh covers the presenter's own work after the latch — the
// snapshot composition (SMOOTH), the palette conversion, the texture upload — measured on
// this machine (g_work_ema_ms: latch → the present call, v2_present_frame). A fixed 3 ms
// (2026-09-12 report: SMOOTH ON on a 60 Hz display slowed the game heavily) left no room
// for the composition: the present missed its refresh, the game — which takes one vsync
// per present under the lock — ran at half speed. Under the lock the game flips right
// after the previous refresh, so a latch several ms earlier still holds that flip.
uint64_t g_latch_ticks = 0;     // when the presenter left its latch sleep
double   g_work_ema_ms = 0.0;   // the presenter's work between the latch and the present call
// the presenter's latch margin before a refresh: its own work after the latch, with room
// (v2_timing.h: FRAME DELAY plans the game's flip to land before this latch)
double v2_presenter_latch_margin_ms(void) {
    if (g_present_ema_ms <= 0.0) return 0.0;
    double margin = g_work_ema_ms * 1.5 + 1.0;
    if (margin < 3.0) margin = 3.0;
    if (margin > g_present_ema_ms * 0.6) margin = g_present_ema_ms * 0.6;
    { static double forced = -1.0;   // debug: V2_LATCH_MARGIN_MS=<ms> pins the margin (the former fixed 3 ms for an A/B)
      if (forced < 0.0) { const char* e = dbg::var("V2_LATCH_MARGIN_MS"); forced = (e && *e) ? atof(e) : 0.0; }
      if (forced > 0.0) margin = forced; }
    return margin;
}
namespace {
void v2_vsync_latch_sleep(void) {
    if (!g_vs_locked.load(std::memory_order_acquire) || g_present_last == 0 || g_present_ema_ms <= 0.0) { g_latch_ticks = 0; return; }
    const double freq = (double)SDL_GetPerformanceFrequency();
    const double margin = v2_presenter_latch_margin_ms();
    const double target_ms = g_present_ema_ms - margin;
    for (;;) {
        const double since = (double)(SDL_GetPerformanceCounter() - g_present_last) / freq * 1000.0;
        if (since >= target_ms || need_quit) break;
        const double left = target_ms - since;
        if (left > 1.5) SDL_Delay((Uint32)(left - 1.0)); else SDL_Delay(0);
    }
    g_latch_ticks = SDL_GetPerformanceCounter();
}
}  // namespace
bool   v2_vsync_locked(void) { return g_vs_locked.load(std::memory_order_acquire); }
double v2_vsync_display_hz(void) { return g_vs_hz_x100.load(std::memory_order_relaxed) / 100.0; }
// SMOOTH AUTO: interpolate only where the 60 Hz schedule is uneven on this display
bool v2_vsync_auto_smooth(void) {
    if (!g_vs_locked.load(std::memory_order_acquire)) return false;
    return !vs_exact_divider(v2_vsync_display_hz(), nullptr);   // no exact divider: the uneven schedule is what SMOOTH evens out
}

// ---------------------------------------------------------------------------
// PACING < VSYNC | VRR > (2026-09-11). VRR = a G-Sync / FreeSync display: the
// present does not wait for a refresh (SDL_RenderSetVSync 0), the game keeps
// its own 60.0 Hz timer (no lock), and the presenter shows every flip the
// moment the game made it — one present per sub-frame, the display follows the
// game's 60 Hz. The game's flip rings a bell (v2_flip_notify, from
// v2_swap_render_buf) the presenter waits on instead of sleeping.
// ---------------------------------------------------------------------------
namespace {
std::mutex g_flip_mx; std::condition_variable g_flip_cv; uint64_t g_flip_seq = 0;
int g_pacing_applied = -1;
}
void v2_flip_notify(void) {
    { std::lock_guard<std::mutex> lk(g_flip_mx); g_flip_seq++; }
    g_flip_cv.notify_all();
}
namespace {
bool v2_pacing_vrr(void) { return v2_options.pacing.load(std::memory_order_relaxed) == Pacing::Vrr; }
// presenter: wait for the game's next flip (VRR pacing), at most `ms` (menus and
// waits without flips still get their presents)
void v2_presenter_wait_flip(uint32_t ms) {
    static uint64_t seen = 0;
    std::unique_lock<std::mutex> lk(g_flip_mx);
    g_flip_cv.wait_for(lk, std::chrono::milliseconds(ms), [] { return g_flip_seq > seen || need_quit; });
    seen = g_flip_seq;
}
// presenter, once per loop: the option changed -> the renderer's vsync follows, the lock starts over
void v2_pacing_apply(SDL_Renderer* r) {
    const Pacing want = v2_options.pacing.load(std::memory_order_relaxed);
    if ((int)want == g_pacing_applied || !r) return;
    g_pacing_applied = (int)want;
#if SDL_VERSION_ATLEAST(2, 0, 18)
    { const int vs = (want == Pacing::Vrr || dbg::is_one("V2_NO_PRESENT_VSYNC")) ? 0 : 1;
      if (SDL_RenderSetVSync(r, vs) == 0) {
          SDL_RendererInfo ri; v2_present_vsync = SDL_GetRendererInfo(r, &ri) == 0 && (ri.flags & SDL_RENDERER_PRESENTVSYNC);
      } else v2_log(Log::Present, "render_v2: SDL_RenderSetVSync(%d) failed: %s\n", vs, SDL_GetError()); }
#endif
    // the lock measures again from scratch under the new pacing
    { std::lock_guard<std::mutex> lk(g_vs_mx); g_vs_acc = 0.0; }
    g_present_n = 0; g_present_ema_ms = 0.0; g_present_last = 0;
    if (g_vs_locked.exchange(false)) v2_log(Log::Present, "render_v2: vsync lock OFF (pacing changed)\n");
    v2_stats.vsync_locked.store(0, std::memory_order_relaxed);
    v2_log(Log::Present, "render_v2: pacing %s (present %s)\n", want == Pacing::Vrr ? "VRR" : "VSYNC", v2_present_vsync ? "waits for the refresh" : "returns at once");
}
}  // namespace
const int SCREEN_WIDTH_V2 = 320;
const int SCREEN_HEIGHT_V2 = 240;
const int RENDER_WIDTH_V2 = 512;   // the linear stride of stableBuffer / tempDrawBuffer = V2_FB_MAX_W (v2_render_funcs.h; the static_assert below) — was the 344-px VGA pitch, a wide frame needs more
const int RENDER_HEIGHT_V2 = 240;
uint32_t tempDrawBuffer_v2[RENDER_WIDTH_V2*RENDER_HEIGHT_V2];

#include "presenter.h"
static_assert(RENDER_WIDTH_V2 == V2_FB_MAX_W, "the presenter's row stride must hold the widest frame");
#include "v2_ui.h"

struct myDrawInfoS_v2* myDrawInfo_v2 = nullptr;
SDL_Window* myWindow_v2 = NULL;
SDL_Renderer* myRenderer_v2 = NULL;
SDL_Texture* myTexture_v2 = NULL;
SDL_PixelFormat *myFormat_v2 = NULL;

// On-screen touch controls (Android): the presenter draws the virtual pad over the picture and
// feeds the fingers through the game's input path. The definitions are further down; the
// desktop builds keep the code compiled but disabled.
namespace {
bool v2_touch_enabled(void);
void v2_touch_draw(SDL_Renderer* renderer);
void v2_touch_handle_event(const SDL_Event* event);
void v2_touch_tick(void);
}


namespace {
// UX stage 9, step 3 — the presenter's own layout (no SDL logical size):
//   the canvas is always the 320x240 raster (square pixels; a 224-row scene sits
//           at the top with black below — 2026-09-06, the ASPECT toggle is gone);
//   INT.SCALE = whole multiples of that canvas only (letterboxed);
//   FILTER  NEAREST = crisp, LINEAR = bilinear on the source, SHARP = nearest
//           pre-scale to the next integer multiple, then linear to the window
//           (crisp pixels, no shimmer at fractional scales);
//   BORDER  BLACK, or GLOW = the frame averaged down to ~40 px wide, drawn linear
//           over the whole output at 28 % brightness behind the picture.
// V2_PRESENT_SHOT=<path.ppm>[:<call>] dumps the composed output once.
SDL_Texture* g_sharp_tex = nullptr; int g_sharp_k = 0, g_sharp_h = 0, g_sharp_w = 0;
int g_tex_filter = -1;   // the sampling the source texture was created with (0 nearest, 1 linear)
SDL_Texture* v2_make_texture(int access, int w, int h, int linear);
// GLOW (2026-10-08): the frame is brought down to the glow's size by halving it step by step —
// each step a bilinear 2 x downscale, i.e. the exact average of a 2 x 2 block — so the glow is the
// true area average of the picture and a one-pixel shift of the picture changes it smoothly.
// Before, one copy took the k x target (or the 1x canvas) straight to 40 x 30: a 24 x (8 x)
// downscale samples two texels per direction of every block — four of 576 — point sampling in
// effect, and a one-pixel shift re-picked every sample: the side bars flickered with every scroll
// step (a player's report; measured on level-1 dumps at k = 3: a 1-px shift changed 48 % of the
// glow's texels by more than 8/255, the chain's 0 %, and the chain's change is linear in the shift).
// The source is sampled linear for the first step whatever its own mode (FILTER NEAREST keeps the
// picture crisp; the glow is a blur by design). The chain's targets are kept per source size.
SDL_Texture* g_glow_chain[8]; int g_glow_n = 0, g_glow_src_w = 0, g_glow_src_h = 0;
void v2_glow_draw(SDL_Texture* src, const SDL_Rect* src_rect, int sw, int sh) {
    if (!src || sw <= 0 || sh <= 0) return;
    if (g_glow_src_w != sw || g_glow_src_h != sh) {
        for (int i = 0; i < g_glow_n; i++) if (g_glow_chain[i]) SDL_DestroyTexture(g_glow_chain[i]);
        g_glow_n = 0; g_glow_src_w = sw; g_glow_src_h = sh;
        int w = sw, h = sh;
        while (w > 40 && g_glow_n < 8) {
            w = (w + 1) / 2; h = (h + 1) / 2;
            if (h < 1) h = 1;
            g_glow_chain[g_glow_n] = v2_make_texture(SDL_TEXTUREACCESS_TARGET, w, h, 1);
            if (!g_glow_chain[g_glow_n]) break;
            g_glow_n++;
        }
        if (g_glow_n) SDL_SetTextureColorMod(g_glow_chain[g_glow_n - 1], 72, 72, 72);   // the last one is the glow: 28 % brightness
    }
    if (!g_glow_n) return;
    SDL_ScaleMode prev = SDL_ScaleModeNearest;
    const bool had_mode = SDL_GetTextureScaleMode(src, &prev) == 0;
    SDL_SetTextureScaleMode(src, SDL_ScaleModeLinear);
    SDL_Texture* from = src; const SDL_Rect* from_rect = src_rect;
    for (int i = 0; i < g_glow_n; i++) {
        SDL_SetRenderTarget(myRenderer_v2, g_glow_chain[i]);
        SDL_RenderCopy(myRenderer_v2, from, from_rect, NULL);
        from = g_glow_chain[i]; from_rect = NULL;
    }
    if (had_mode) SDL_SetTextureScaleMode(src, prev);
    SDL_SetRenderTarget(myRenderer_v2, NULL);
    SDL_RenderCopy(myRenderer_v2, g_glow_chain[g_glow_n - 1], NULL, NULL);
}
SDL_Texture* v2_make_texture(int access, int w, int h, int linear) {
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, linear ? "1" : "0");   // sampled at creation time
    SDL_Texture* tx = SDL_CreateTexture(myRenderer_v2, SDL_PIXELFORMAT_RGBA8888, access, w, h);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    return tx;
}

// UX stage 11 tail: FILTER < XBRZ | HQX > — the frame after the palette scaled by an integer k on the
// CPU (xBRZ 1.8: 2-6x, row slices on several threads; hqx: 2-4x, LUT), uploaded as ARGB8888 and
// stretched linearly for the remainder; FILTER < NONE > — the raster 1:1 in the middle of the window.
SDL_Texture* g_hq_tex = nullptr; int g_hq_w = 0, g_hq_h = 0;
std::vector<uint32_t> g_hq_src, g_hq_dst;
bool v2_present_hq(Filter filter, int PW, int H, double s, int* k_out) {
    const int kmax = (filter == Filter::Xbrz) ? 6 : 4;
    int k = (int)s; if (k < 2) k = 2; if (k > kmax) k = kmax;
    const size_t n = (size_t)PW * H;
    g_hq_src.resize(n); g_hq_dst.resize(n * (size_t)k * k);
    // the frame is the left PW columns of the RENDER_WIDTH_V2-wide buffer;
    // SDL_PIXELFORMAT_RGBA8888 is 0xRRGGBBAA as a uint32, the scalers take 0xAARRGGBB
    for (int y = 0; y < H; y++) {
        const uint32_t* row = tempDrawBuffer_v2 + (size_t)y * RENDER_WIDTH_V2; uint32_t* out = g_hq_src.data() + (size_t)y * PW;
        for (int x = 0; x < PW; x++) out[x] = 0xFF000000u | (row[x] >> 8);
    }
    if (filter == Filter::Xbrz) {
        static const xbrz::ScalerCfg cfg;
        unsigned nt = std::thread::hardware_concurrency(); if (nt < 1) nt = 1; if (nt > 8) nt = 8; if ((int)nt > H / 16) nt = (unsigned)(H / 16);
        std::vector<std::thread> th; int y0 = 0;
        const uint32_t* src = g_hq_src.data(); uint32_t* dst = g_hq_dst.data();
        for (unsigned t = 0; t < nt; t++) {
            const int y1 = (t + 1 == nt) ? H : (int)((long long)H * (t + 1) / nt);
            th.emplace_back([=] { xbrz::scale((size_t)k, src, dst, PW, H, xbrz::ColorFormat::ARGB, cfg, y0, y1); });
            y0 = y1;
        }
        for (std::thread& t : th) t.join();
    } else {
        static bool inited = false; if (!inited) { hqxInit(); inited = true; }
        (k == 2 ? hq2x_32 : k == 3 ? hq3x_32 : hq4x_32)(g_hq_src.data(), g_hq_dst.data(), PW, H);
    }
    if (!g_hq_tex || g_hq_w != PW * k || g_hq_h != H * k) {
        if (g_hq_tex) SDL_DestroyTexture(g_hq_tex);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        g_hq_tex = SDL_CreateTexture(myRenderer_v2, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, PW * k, H * k);
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
        g_hq_w = PW * k; g_hq_h = H * k;
    }
    if (!g_hq_tex) return false;
    SDL_UpdateTexture(g_hq_tex, NULL, g_hq_dst.data(), PW * k * (int)sizeof(uint32_t));
    *k_out = k;
    return true;
}

// the picture's place in the window for a canvas cw x ch: the largest fit (whole multiples only
// under INT.SCALE), centred; FILTER NONE = the raster itself, 1:1. *s_out = the scale used.
SDL_Rect v2_present_dst(int cw, int ch, Filter filter, bool integer, int* W, int* Hout, double* s_out) {
    *W = 0; *Hout = 0;
    SDL_GetRendererOutputSize(myRenderer_v2, W, Hout);
    double s = (*W > 0 && *Hout > 0) ? ((double)*W / cw < (double)*Hout / ch ? (double)*W / cw : (double)*Hout / ch) : 1.0;
    if (integer) { s = (double)(int)s; if (s < 1.0) s = 1.0; }
    const int dw = (int)(cw * s + 0.5), dh = (int)(ch * s + 0.5);
    SDL_Rect dst = { (*W - dw) / 2, (*Hout - dh) / 2, dw, dh };
    if (filter == Filter::None) dst = SDL_Rect{ (*W - cw) / 2, (*Hout - ch) / 2, cw, ch };   // NONE: the raster itself, 1:1
    *s_out = s;
    return dst;
}
// V2_PRESENT_SHOT=<path.ppm>[:<call>] or <path>:f<game frame> dumps the composed output once (UX
// stage 8: a shot at a known point of a replay); kx = the sub-pixel presentation's k (0 = flat)
void v2_present_shot(const SDL_Rect& dst, Filter filter, bool integer, Border border, int H, int kx) {
    static int shot = -1, at = 1, at_frame = -1, calls = 0; static const char* path = nullptr; static char pbuf[512];
    if (shot < 0) {
        const char* e = dbg::var("V2_PRESENT_SHOT");
        shot = (e && *e) ? 0 : 2;
        if (shot == 0) { snprintf(pbuf, sizeof pbuf, "%s", e); char* c = strrchr(pbuf, ':');
                         if (c && c[1]) { if (c[1] == 'f') at_frame = atoi(c + 2); else at = atoi(c + 1); *c = 0; } path = pbuf; }
    }
    calls++;
    if (shot == 0 && (at_frame >= 0 ? v2_frame_now() >= at_frame : calls >= at)) {
        int W = 0, Hout = 0; SDL_GetRendererOutputSize(myRenderer_v2, &W, &Hout);
        std::vector<uint8_t> px((size_t)W * Hout * 3);
        if (SDL_RenderReadPixels(myRenderer_v2, NULL, SDL_PIXELFORMAT_RGB24, px.data(), W * 3) == 0) {
            FILE* f = fopen(path, "wb");
            if (f) { fprintf(f, "P6\n%d %d\n255\n", W, Hout); fwrite(px.data(), 1, px.size(), f); fclose(f); }
            v2_log(Log::Present, "V2-PRESENT-SHOT: %s %dx%d picture %dx%d at (%d,%d) filter=%d int=%d border=%d H=%d kx=%d\n",
                    path, W, Hout, dst.w, dst.h, dst.x, dst.y, (int)filter, (int)integer, (int)border, H, kx);
        }
        shot = 1;
    }
}
// the end of a present: the presenter's work since its latch (v2_vsync_latch_sleep sizes the
// margin by it), the present itself, the display's vsync handed to the game
void v2_present_end(void) {
    if (g_latch_ticks) {
        const double w = (double)(SDL_GetPerformanceCounter() - g_latch_ticks) / (double)SDL_GetPerformanceFrequency() * 1000.0;
        g_work_ema_ms = g_work_ema_ms > 0.0 ? g_work_ema_ms * 0.9 + w * 0.1 : w;
        v2_stats.presenter_ms_x100.store((int)(g_work_ema_ms * 100.0 + 0.5), std::memory_order_relaxed);
    }
    SDL_RenderPresent(myRenderer_v2);
    v2_vsync_on_present();   // the display's vsync -> the game's (see the module above)
}

void v2_present_frame(int H) {
    const int PW = v2_present_w;
    const Filter filter = v2_options.filter.load();
    const bool integer = v2_options.integer_scale.load();
    const Border border = v2_options.border.load();
    const int want = (filter == Filter::Linear) ? 1 : 0;
    if (g_tex_filter != want || !myTexture_v2) {
        if (myTexture_v2) SDL_DestroyTexture(myTexture_v2);
        myTexture_v2 = v2_make_texture(SDL_TEXTUREACCESS_STREAMING, RENDER_WIDTH_V2, RENDER_HEIGHT_V2, want);
        g_tex_filter = want;
    }
    if (!myTexture_v2) return;
    SDL_UpdateTexture(myTexture_v2, NULL, tempDrawBuffer_v2, RENDER_WIDTH_V2 * sizeof(uint32_t));
    int W = 0, Hout = 0; double s = 1.0;
    // the canvas: the frame's width x the 240-row raster (H is always SCREEN_HEIGHT_V2)
    const SDL_Rect dst = v2_present_dst(PW, H, filter, integer, &W, &Hout, &s);
    SDL_Rect src = { 0, 0, PW, H };
    SDL_SetRenderDrawColor(myRenderer_v2, 0, 0, 0, 255);
    SDL_RenderClear(myRenderer_v2);
    if (border == Border::Glow) v2_glow_draw(myTexture_v2, &src, PW, H);   // GLOW: the canvas averaged down, over the whole output
    bool drawn = false;
    if (filter == Filter::Sharp) {
        int k = (int)s; if (k < s) k++; if (k < 1) k = 1; if (k > 8) k = 8;
        if (!g_sharp_tex || g_sharp_k != k || g_sharp_h != H || g_sharp_w != PW) {
            if (g_sharp_tex) SDL_DestroyTexture(g_sharp_tex);
            g_sharp_tex = v2_make_texture(SDL_TEXTUREACCESS_TARGET, PW * k, H * k, 1);
            g_sharp_k = k; g_sharp_h = H; g_sharp_w = PW;
        }
        if (g_sharp_tex) {
            SDL_SetRenderTarget(myRenderer_v2, g_sharp_tex);
            SDL_RenderCopy(myRenderer_v2, myTexture_v2, &src, NULL);   // nearest, exact integer k
            SDL_SetRenderTarget(myRenderer_v2, NULL);
            SDL_RenderCopy(myRenderer_v2, g_sharp_tex, NULL, &dst);   // linear to the window
            drawn = true;
        }
    }
    if (filter == Filter::Xbrz || filter == Filter::Hqx) {
        int k = 0;
        if (v2_present_hq(filter, PW, H, s, &k)) { SDL_RenderCopy(myRenderer_v2, g_hq_tex, NULL, &dst); drawn = true; }
    }
    if (!drawn) SDL_RenderCopy(myRenderer_v2, myTexture_v2, &src, &dst);
    v2_touch_draw(myRenderer_v2);
    v2_present_shot(dst, filter, integer, border, H, 0);
    v2_present_end();
}
}  // namespace

// ============================================================================
// Sub-pixel presentation (2026-09-15, SUBPIXEL < OFF | ON >, compose.h V2PresentLayers): a
// tile frame arrives as 1x layers and is composed here on the GPU into a k x render target —
// every layer's art scaled by the integer k (nearest: a game pixel is a k x k block), every
// layer placed at a device pixel, i.e. at 1/k of a game pixel. The work stays that of a 1x
// frame: the layers' pixels go through the palette into one streaming atlas texture (the
// coverage is the alpha), one SDL_RenderCopy per layer or command, then the target reaches the
// window as the flat frame would (FILTER NEAREST / NONE sample it nearest, the rest linear — the
// SHARP look; xBRZ and HQX need the 1x frame and are not applied). The overlay (F1 menu, STATS,
// toasts) is drawn into a transparent 1x texture stretched over the picture. Debug:
// V2_KX_SELFTEST=1 reads the target back and compares it with the flat frame scaled by k (composed
// beside the layers then, laid out in stableBuffer) — 0 differing pixels expected while nothing
// is interpolated; V2_PRESENT_DUMP writes the target (RGB) instead of the 1x canvas.
// ============================================================================
namespace {
constexpr int KX_ATLAS_W = 2048, KX_ATLAS_H = 1024;
SDL_Texture* g_kx_atlas = nullptr;                  // RGBA8888 streaming, nearest, blended
std::vector<uint32_t> g_kx_stage;                   // the atlas's staging pixels (the rows used are uploaded)
SDL_Texture* g_kx_target = nullptr; int g_kx_tw = 0, g_kx_th = 0, g_kx_tlin = -1;
SDL_Texture* g_kx_overlay = nullptr;                // the 1x overlay, RENDER_WIDTH_V2 x RENDER_HEIGHT_V2, blended
uint8_t g_kx_hud[V2_FB_MAX_W * 64];                // the HUD band laid out (indexed)
bool g_kx_failed = false;                           // a texture could not be created: the flat frame from then on
// the shelf packer over the atlas: the layers of one frame left to right, a new shelf when the row is full
int g_pk_x = 0, g_pk_y = 0, g_pk_h = 0, g_pk_used_w = 0, g_pk_used_h = 0;
struct KxOp { SDL_Rect src, dst, clip; bool clipped, blend; };
std::vector<KxOp> g_kx_ops;
void kx_pack_reset(void) { g_pk_x = g_pk_y = g_pk_h = g_pk_used_w = g_pk_used_h = 0; g_kx_ops.clear(); }
bool kx_pack(int w, int h, int* x, int* y) {
    if (w > KX_ATLAS_W || h > KX_ATLAS_H) return false;
    if (g_pk_x + w > KX_ATLAS_W) { g_pk_y += g_pk_h; g_pk_x = 0; g_pk_h = 0; }
    if (g_pk_y + h > KX_ATLAS_H) return false;
    *x = g_pk_x; *y = g_pk_y; g_pk_x += w; if (h > g_pk_h) g_pk_h = h;
    if (g_pk_x > g_pk_used_w) g_pk_used_w = g_pk_x;
    if (g_pk_y + h > g_pk_used_h) g_pk_used_h = g_pk_y + h;
    return true;
}
// the queued copies drawn from the atlas (its used area uploaded first; an opaque layer — the
// background, the HUD band — is copied without blending, a covered one blended), then the packer
// starts over — a frame whose layers outgrow the atlas is drawn in several rounds, in order
void kx_flush(void) {
    if (!g_kx_ops.empty()) {
        const SDL_Rect up = { 0, 0, g_pk_used_w, g_pk_used_h };
        SDL_UpdateTexture(g_kx_atlas, &up, g_kx_stage.data(), KX_ATLAS_W * (int)sizeof(uint32_t));
        int blend = -1;
        for (const KxOp& op : g_kx_ops) {
            if ((int)op.blend != blend) { blend = op.blend; SDL_SetTextureBlendMode(g_kx_atlas, blend ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE); }
            SDL_RenderSetClipRect(myRenderer_v2, op.clipped ? &op.clip : NULL);
            SDL_RenderCopy(myRenderer_v2, g_kx_atlas, &op.src, &op.dst);
        }
        SDL_RenderSetClipRect(myRenderer_v2, NULL);
    }
    kx_pack_reset();
}
// a layer into the atlas through the palette (coverage 0 = transparent) and its copy queued at
// its device rectangle, scaled by k, under the given clip
void kx_layer(const V2PresentLayer& layer, const Uint32* lut, int k, const SDL_Rect* clip) {
    if (!layer.px || layer.w <= 0 || layer.h <= 0) return;
    int ax = 0, ay = 0;
    if (!kx_pack(layer.w, layer.h, &ax, &ay)) { kx_flush(); if (!kx_pack(layer.w, layer.h, &ax, &ay)) return; }   // larger than the atlas: no layer is (at most 520 x 249)
    for (int y = 0; y < layer.h; y++) {
        const uint8_t* p = layer.px + (size_t)y * layer.stride;
        const uint8_t* c = layer.cov ? layer.cov + (size_t)y * layer.stride : nullptr;
        uint32_t* o = g_kx_stage.data() + (size_t)(ay + y) * KX_ATLAS_W + ax;
        if (c) for (int x = 0; x < layer.w; x++) o[x] = c[x] ? lut[p[x]] : 0u;
        else   for (int x = 0; x < layer.w; x++) o[x] = lut[p[x]];
    }
    KxOp op; op.src = SDL_Rect{ ax, ay, layer.w, layer.h }; op.dst = SDL_Rect{ layer.dx, layer.dy, layer.w * k, layer.h * k };
    op.clipped = clip != nullptr; op.clip = clip ? *clip : SDL_Rect{ 0, 0, 0, 0 }; op.blend = layer.cov != nullptr;
    g_kx_ops.push_back(op);
}
// a command layer by its clip mode (compose.h V2PresentLayer::clip): 0 — the frame's clip;
// 1 — inside the engine's window only (the page's records); 2 — outside it only (the strip
// sprites): the complement of the window within the frame's clip is up to four rectangles,
// the layer packed once and copied under each (kx_layer_rects)
void kx_layer_rects(const V2PresentLayer& layer, const Uint32* lut, int k, const SDL_Rect* rects, int n) {
    if (!layer.px || layer.w <= 0 || layer.h <= 0 || n <= 0) return;
    int ax = 0, ay = 0;
    if (!kx_pack(layer.w, layer.h, &ax, &ay)) { kx_flush(); if (!kx_pack(layer.w, layer.h, &ax, &ay)) return; }
    for (int y = 0; y < layer.h; y++) {
        const uint8_t* p = layer.px + (size_t)y * layer.stride;
        const uint8_t* c = layer.cov ? layer.cov + (size_t)y * layer.stride : nullptr;
        uint32_t* o = g_kx_stage.data() + (size_t)(ay + y) * KX_ATLAS_W + ax;
        if (c) for (int x = 0; x < layer.w; x++) o[x] = c[x] ? lut[p[x]] : 0u;
        else   for (int x = 0; x < layer.w; x++) o[x] = lut[p[x]];
    }
    for (int i = 0; i < n; i++) {
        if (rects[i].w <= 0 || rects[i].h <= 0) continue;
        KxOp op; op.src = SDL_Rect{ ax, ay, layer.w, layer.h }; op.dst = SDL_Rect{ layer.dx, layer.dy, layer.w * k, layer.h * k };
        op.clipped = true; op.clip = rects[i]; op.blend = layer.cov != nullptr;
        g_kx_ops.push_back(op);
    }
}
SDL_Rect kx_rect_and(const SDL_Rect& a, const SDL_Rect& b) {
    const int x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
    const int x1 = (a.x + a.w) < (b.x + b.w) ? (a.x + a.w) : (b.x + b.w), y1 = (a.y + a.h) < (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    return SDL_Rect{ x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0 };
}
void kx_layer_mode(const V2PresentLayer& layer, const Uint32* lut, int k, const SDL_Rect& frame, const SDL_Rect& win) {
    if (layer.clip == 1) { const SDL_Rect r = kx_rect_and(frame, win); kx_layer_rects(layer, lut, k, &r, 1); return; }
    if (layer.clip == 2) {
        const SDL_Rect w = kx_rect_and(frame, win);   // the window within the frame; its complement in the frame:
        SDL_Rect r[4];
        r[0] = SDL_Rect{ frame.x, frame.y, w.x - frame.x, frame.h };                                           // left of the window
        r[1] = SDL_Rect{ w.x + w.w, frame.y, (frame.x + frame.w) - (w.x + w.w), frame.h };                     // right of it
        r[2] = SDL_Rect{ w.x, frame.y, w.w, w.y - frame.y };                                                   // above it
        r[3] = SDL_Rect{ w.x, w.y + w.h, w.w, (frame.y + frame.h) - (w.y + w.h) };                             // below it
        if (w.w <= 0 || w.h <= 0) { kx_layer_rects(layer, lut, k, &frame, 1); return; }                            // no window in the frame: everything is outside
        kx_layer_rects(layer, lut, k, r, 4);
        return;
    }
    kx_layer(layer, lut, k, &frame);
}
SDL_Texture* kx_texture(int access, int w, int h, SDL_ScaleMode mode, bool blend) {
    SDL_Texture* t = SDL_CreateTexture(myRenderer_v2, SDL_PIXELFORMAT_RGBA8888, access, w, h);
    if (t) { SDL_SetTextureScaleMode(t, mode); if (blend) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND); }
    return t;
}
// the palette mapped once per present (256 SDL_MapRGBA calls, alpha 255: the atlas is blended by
// the coverage), then a table lookup per pixel
void kx_palette_lut(Uint32 lut[256]) {
    for (int c = 0; c < 256; c++) { const SDL_Color& sc = myDrawInfo_v2->drawPalette[c]; lut[c] = SDL_MapRGBA(myFormat_v2, sc.r, sc.g, sc.b, 255); }
}
// V2_KX_SELFTEST / V2_PRESENT_DUMP on the k x target (called while it is the render target): one
// readback, RGB24. The selftest's reference is the flat frame in stableBuffer (rows 0..175 the
// map, the HUD band laid out below, or a full-screen scene's rows) through the same palette,
// each game pixel a k x k block; every differing device pixel is counted, the first 20 differing
// presents are reported one by one, a summary every 100 presents. 0 differing is the expectation
// with motion=0, camera=0 and SMOOTH NONE on a level without a parallax layer (or parallax=0): on
// a parallax level the layers place the parallax at 1/k of its factor (compose.cpp par_shift —
// the flat frame has it at the whole (camera x f) >> 8), so the two differ by design wherever the
// camera's sub-frame thirds leave a fraction (2026-10-08: the intro's village scene, f = 0x40,
// the pan from f412 of level1.inp — the sky's dither 1 device px apart at r1 / r2 of every frame).
void kx_debug(const V2PresentLayers& layers, int TW, int TH, int k) {
    static const bool selftest = dbg::is_set("V2_KX_SELFTEST");
    static int dump = -1; static char dir[480]; static int from = 0, to = -1, dn = 0;
    if (dump < 0) {
        const char* e = dbg::var("V2_PRESENT_DUMP"); dump = 0;
        if (e && *e) { snprintf(dir, sizeof dir, "%s", e); char* c = strrchr(dir, ':');
                       if (c && sscanf(c + 1, "%d-%d", &from, &to) == 2) { *c = 0; dump = 1; } }
    }
    const bool want_dump = dump == 1 && v2_frame_now() >= from && v2_frame_now() <= to && dn < 4000;
    if (!selftest && !want_dump) return;
    static std::vector<uint8_t> rb; rb.resize((size_t)TW * TH * 3);
    if (SDL_RenderReadPixels(myRenderer_v2, NULL, SDL_PIXELFORMAT_RGB24, rb.data(), TW * 3) != 0) return;
    if (want_dump) {
        char path[560]; snprintf(path, sizeof path, "%s/pf_%04d_f%d_%u_%s%d_kx%d.ppm", dir, dn, v2_frame_now(), (unsigned)SDL_GetTicks(),
                                 v2_smooth_effective() ? "sm" : "tick", v2_smooth_last_reason, k);
        if (FILE* f = fopen(path, "wb")) { fprintf(f, "P6\n%d %d\n255\n", TW, TH); fwrite(rb.data(), 1, rb.size(), f); fclose(f); }
        dn++;
    }
    if (selftest && v2_present_ref_valid) {
        static int n = 0, ndiff = 0, shown = 0; static long long px_diff = 0;
        n++;
        const uint8_t* ref = myDrawInfo_v2->stableBuffer;
        int diff = 0, fx0 = -1, fy0 = -1; uint8_t g0[3] = { 0, 0, 0 }; SDL_Color w0 = { 0, 0, 0, 0 };
        for (int y = 0; y < TH; y++) {
            const uint8_t* rrow = ref + (size_t)(y / k) * RENDER_WIDTH_V2;
            const uint8_t* g = rb.data() + (size_t)y * TW * 3;
            for (int x = 0; x < TW; x++) {
                const SDL_Color& c = myDrawInfo_v2->drawPalette[rrow[x / k]];
                if (g[x * 3] != c.r || g[x * 3 + 1] != c.g || g[x * 3 + 2] != c.b) {
                    if (!diff) { fx0 = x; fy0 = y; g0[0] = g[x * 3]; g0[1] = g[x * 3 + 1]; g0[2] = g[x * 3 + 2]; w0 = c; }
                    diff++;
                }
            }
        }
        if (diff) {
            ndiff++; px_diff += diff;
            if (shown < 20) { shown++; v2_log(Log::Present, "V2-KX-SELFTEST present=%d f%d k=%d W=%d rows=%d smooth=%d diff=%d first=(%d,%d) got=%02X%02X%02X want=%02X%02X%02X\n",
                                              n, v2_frame_now(), k, layers.w, layers.rows, v2_smooth_effective() ? 1 : 0, diff, fx0, fy0, g0[0], g0[1], g0[2], w0.r, w0.g, w0.b); }
            // debug: V2_KX_SELFTEST_DUMP=<dir> — the first 6 differing presents as PPM pairs, the
            // target (kx_<n>_got.ppm) and the reference scaled by k (kx_<n>_want.ppm)
            static int sdump = -1; static const char* sdir = nullptr; static int sdn = 0;
            if (sdump < 0) { sdir = dbg::var("V2_KX_SELFTEST_DUMP"); sdump = (sdir && *sdir) ? 1 : 0; }
            if (sdump == 1 && sdn < 6) {
                char path[560];
                snprintf(path, sizeof path, "%s/kx_%d_f%d_got.ppm", sdir, n, v2_frame_now());
                if (FILE* f = fopen(path, "wb")) { fprintf(f, "P6\n%d %d\n255\n", TW, TH); fwrite(rb.data(), 1, rb.size(), f); fclose(f); }
                snprintf(path, sizeof path, "%s/kx_%d_f%d_want.ppm", sdir, n, v2_frame_now());
                if (FILE* f = fopen(path, "wb")) {
                    fprintf(f, "P6\n%d %d\n255\n", TW, TH);
                    for (int y = 0; y < TH; y++) {
                        const uint8_t* rrow = ref + (size_t)(y / k) * RENDER_WIDTH_V2;
                        for (int x = 0; x < TW; x++) { const SDL_Color& c = myDrawInfo_v2->drawPalette[rrow[x / k]]; fputc(c.r, f); fputc(c.g, f); fputc(c.b, f); }
                    }
                    fclose(f);
                }
                sdn++;
            }
        }
        if (n % 100 == 0) v2_log(Log::Present, "V2-KX-SELFTEST-SUM presents=%d differing=%d px=%lld k=%d\n", n, ndiff, px_diff, k);
    }
}
}  // namespace

int v2_present_scale_k(int cw) {   // presenter.h: the k for a frame cw wide — FILTER SHARP's pre-scale of the same window
#ifdef HEADLESS
    (void)cw; return 0;   // no presentation: the flat path (its buffers feed the tests)
#else
    if (!myRenderer_v2 || g_kx_failed) return 0;
    const Filter filter = v2_options.filter.load();
    if (filter == Filter::None) return 1;   // NONE: the raster 1:1
    int W = 0, Hout = 0; double s = 1.0;
    v2_present_dst(cw, RENDER_HEIGHT_V2, filter, v2_options.integer_scale.load(), &W, &Hout, &s);
    if (W <= 0 || Hout <= 0) return 0;
    int k = (int)s; if (k < s) k++; if (k < 1) k = 1; if (k > 8) k = 8;
    return k;
#endif
}

namespace {
void v2_present_layers(const V2PresentLayers& layers) {
    // debug: V2_SMOOTH_TIME=1 — this path's own cost per present, avg/max every 2 s, split into
    // `target` (the palette, the layers into the atlas and the copies into the target; the
    // selftest's / dump's readback when on) and `window` (the target and the overlay into the
    // window) — the first is mostly this thread's own work, the second the renderer's
    static const bool kx_time = dbg::is_set("V2_SMOOTH_TIME");
    const uint64_t kx_t0 = kx_time ? SDL_GetPerformanceCounter() : 0;
    uint64_t kx_t1 = kx_t0;
    struct KxTime { uint64_t t0; const uint64_t* t1; int on; ~KxTime() { if (!on) return;
        static double acc = 0.0, acc_t = 0.0, mx = 0.0; static int n = 0; static uint32_t last_ms = 0;
        const double f = (double)SDL_GetPerformanceFrequency() / 1000.0;
        const double ms = (double)(SDL_GetPerformanceCounter() - t0) / f, ms_t = (double)(*t1 - t0) / f;
        acc += ms; acc_t += ms_t; if (ms > mx) mx = ms; n++;
        const uint32_t now = SDL_GetTicks(); if (last_ms == 0) last_ms = now;
        if (now - last_ms >= 2000) { v2_log(Log::Present, "V2-KX-TIME presents=%d avg=%.2fms (target %.2f, window %.2f) max=%.2fms\n", n, n ? acc / n : 0.0, n ? acc_t / n : 0.0, n ? (acc - acc_t) / n : 0.0, mx);
                                     acc = 0.0; acc_t = 0.0; mx = 0.0; n = 0; last_ms = now; } } } kx_timer{ kx_t0, &kx_t1, kx_time };
    const int k = layers.k, W = layers.w, TW = W * k, TH = RENDER_HEIGHT_V2 * k;
    const Filter filter = v2_options.filter.load();
    const bool integer = v2_options.integer_scale.load();
    const Border border = v2_options.border.load();
    const int want_lin = (filter == Filter::Nearest || filter == Filter::None) ? 0 : 1;   // how the target is sampled into the window
    if (!g_kx_atlas) { g_kx_atlas = kx_texture(SDL_TEXTUREACCESS_STREAMING, KX_ATLAS_W, KX_ATLAS_H, SDL_ScaleModeNearest, true); g_kx_stage.assign((size_t)KX_ATLAS_W * KX_ATLAS_H, 0u); }
    if (!g_kx_overlay) g_kx_overlay = kx_texture(SDL_TEXTUREACCESS_STREAMING, RENDER_WIDTH_V2, RENDER_HEIGHT_V2, SDL_ScaleModeLinear, true);
    if (!g_kx_target || g_kx_tw != TW || g_kx_th != TH || g_kx_tlin != want_lin) {
        if (g_kx_target) SDL_DestroyTexture(g_kx_target);
        g_kx_target = kx_texture(SDL_TEXTUREACCESS_TARGET, TW, TH, want_lin ? SDL_ScaleModeLinear : SDL_ScaleModeNearest, false);
        g_kx_tw = TW; g_kx_th = TH; g_kx_tlin = want_lin;
    }
    if (!g_kx_atlas || !g_kx_overlay || !g_kx_target) {
        if (!g_kx_failed) v2_log(Log::Present, "render_v2: the sub-pixel presentation cannot create its textures (%s) — the flat frame from now on\n", SDL_GetError());
        g_kx_failed = true;   // v2_present_scale_k returns 0: the next frame comes flat
        v2_present_end();
        return;
    }
    SDL_SetTextureScaleMode(g_kx_overlay, want_lin ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
    Uint32 lut[256]; kx_palette_lut(lut);
    const SDL_Color& idx0 = myDrawInfo_v2->drawPalette[0];   // the flat frame shows index 0 where nothing is painted (below a scene's rows)
    // the layers into the target: the background under the map clip; the commands, the priority
    // layer and the text under the sprite clip; the HUD band below the map
    SDL_SetRenderTarget(myRenderer_v2, g_kx_target);
    SDL_SetRenderDrawColor(myRenderer_v2, idx0.r, idx0.g, idx0.b, 255);
    SDL_RenderClear(myRenderer_v2);
    kx_pack_reset();
    const SDL_Rect map_clip = { 0, 0, TW, layers.map_h * k }, spr_clip = { 0, 0, TW, layers.clip_h * k };
    if (layers.par0.px) kx_layer(layers.par0, lut, k, &map_clip);   // a parallax level: the layer under the tiles (the presentation camera)
    kx_layer(layers.bg, lut, k, &map_clip);
    for (int i = 0; i < layers.prio_after; i++) kx_layer_mode(layers.cmd[i], lut, k, spr_clip, layers.win);   // the records inside the engine's window, the strip sprites outside (v2_render_funcs.h V2StripList)
    if (layers.par1.px) kx_layer(layers.par1, lut, k, &spr_clip);   // ... its priority-1 cells over the sprites
    if (layers.prio.px) kx_layer(layers.prio, lut, k, &spr_clip);   // ... the map's flagged tiles over the sprites
    for (int i = layers.prio_after; i < layers.n_cmd; i++) kx_layer_mode(layers.cmd[i], lut, k, spr_clip, layers.win);
    kx_layer(layers.ui, lut, k, &spr_clip);
    if (!layers.rows) {   // the HUD band: the 320-px art centred, the wall on the wings, the badges (v2_layout_hud_band)
        v2_layout_hud_band(g_kx_hud, V2_FB_MAX_W, W, layers.hud, layers.badges);
        const V2PresentLayer hb = { g_kx_hud, nullptr, W, 64, V2_FB_MAX_W, 0, 176 * k };
        kx_layer(hb, lut, k, nullptr);
    }
    kx_flush();
    kx_debug(layers, TW, TH, k);
    if (kx_time) kx_t1 = SDL_GetPerformanceCounter();
    SDL_SetRenderTarget(myRenderer_v2, NULL);
    // the target to the window, where the flat frame would go
    int Wo = 0, Ho = 0; double s = 1.0;
    const SDL_Rect dst = v2_present_dst(W, RENDER_HEIGHT_V2, filter, integer, &Wo, &Ho, &s);
    SDL_SetRenderDrawColor(myRenderer_v2, 0, 0, 0, 255);
    SDL_RenderClear(myRenderer_v2);
    if (border == Border::Glow) v2_glow_draw(g_kx_target, NULL, TW, TH);   // GLOW: the k x target averaged down, over the whole output
    SDL_RenderCopy(myRenderer_v2, g_kx_target, NULL, &dst);
    // the overlay: the 1x RGBA buffer cleared to transparent, the menu / STATS / toast drawn into
    // it (the boxes darken by alpha), stretched over the picture as the flat frame carries it —
    // uploaded and drawn only when something was drawn (the ordinary frame has no overlay)
    {
        memset(tempDrawBuffer_v2, 0, sizeof tempDrawBuffer_v2);
        const int content_h = layers.rows ? layers.rows : 240;
        if (v2_ui_draw(tempDrawBuffer_v2, RENDER_WIDTH_V2, content_h, myFormat_v2, true)) {
            SDL_UpdateTexture(g_kx_overlay, NULL, tempDrawBuffer_v2, RENDER_WIDTH_V2 * (int)sizeof(uint32_t));
            const SDL_Rect osrc = { 0, 0, W, RENDER_HEIGHT_V2 };
            SDL_RenderCopy(myRenderer_v2, g_kx_overlay, &osrc, &dst);
        }
    }
    v2_touch_draw(myRenderer_v2);
    v2_present_shot(dst, filter, integer, border, RENDER_HEIGHT_V2, k);
    v2_present_end();
}
}  // namespace
std::atomic<uint16_t> input_keys_v2{0};   // presenter.h
bool need_quit_v2 = false;  // Не используется, но оставим для совместимости

unsigned int plane4_to_linear_v2(unsigned int plane, unsigned int offset)
{
  return offset * 4 + plane;
}

uint32_t planar_to_linear_v2(uint32_t x, uint32_t y)
{
  return (y * RENDER_WIDTH_V2 + x);
}

void updateDraw_v2()
{
  static int call_count = 0;
  call_count++;

  // stableBuffer is now linear (y*344+x), no page offset needed.
  uint8_t* buf = myDrawInfo_v2->stableBuffer;

  // Black-screen forensics (2026-08-28 user report: sound+gameplay alive,
  // window black): once a second sum the presented pixel bytes and the
  // palette — tells WHICH stage is dark (pixels vs palette vs blit).
  {
    static const bool diag = dbg::is_set("V2_PRESENT_DIAG");
    static uint32_t last_ms = 0;
    uint32_t now = SDL_GetTicks();
    if (diag && now - last_ms >= 1000) {
      last_ms = now;
      uint32_t psum = 0, palsum = 0;
      for (int i = 0; i < RENDER_HEIGHT_V2 * RENDER_WIDTH_V2; i += 7) psum += buf[i];
      for (int i = 0; i < 256; i++) {
        auto& c = myDrawInfo_v2->drawPalette[i];
        palsum += c.r + c.g + c.b;
      }
      uint32_t vsum = 0, rsum = 0, dsum = 0;
      for (int i = 0; i < 65536 * 4; i += 97) vsum += g_engine.video.vga[i];
      for (int i = 0; i < 320 * 240; i += 7) rsum += g_engine.frame.render_buf[i];
      for (int i = 0; i < 320 * 176; i += 7) dsum += v2_display_buf[i];
      v2_log(Log::Present, "V2-PRESENT: calls=%d stable_sum=%u pal_sum=%u pubvalid=%d "
              "vga_sum=%u rbuf_sum=%u dbuf_sum=%u crtc=%04X pan=%u\n",
              call_count, psum, palsum, (int)v2_display_palette_valid,
              vsum, rsum, dsum, g_engine.video.crtc, g_engine.video.pan);
    }
  }

  // the sub-pixel presentation (compose.h V2PresentLayers): the frame arrived as layers — they
  // are composed on the GPU there, the overlay drawn over the picture inside (V2_UI_SHOT below
  // belongs to the flat path)
  if (v2_present_layers_cur) { v2_present_layers(*v2_present_layers_cur); return; }

  // the palette mapped once per present (256 SDL_MapRGBA calls), then a table lookup per
  // pixel — the per-pixel call sat on the presenter's critical path after the vsync latch
  {
    Uint32 lut[256];
    for (int c = 0; c < 256; c++) {
      const SDL_Color& sc = myDrawInfo_v2->drawPalette[c];
      lut[c] = SDL_MapRGBA(myFormat_v2, sc.r, sc.g, sc.b, sc.a);
    }
    for (int i = 0; i < RENDER_HEIGHT_V2 * RENDER_WIDTH_V2; i++) tempDrawBuffer_v2[i] = lut[buf[i]];
  }
  
  // The DOS raster is 320x240 Mode X (square pixels): 176 viewport + the 64-row
  // HUD band (reference_vga_mode_x: split at line 176, HUD rows 176..239). So a
  // normal level's picture is the full 240 rows — step 3 wrongly cut it to 200
  // (a 24-row HUD) and lost the bottom 40 HUD rows (2026-09-06 report). A
  // full-screen LVX scene / an LVX_TALL224 level shows its map rows (224) with
  // no HUD band and black below; content_h only places the overlay's toast
  // above that bottom edge — the presented canvas is always the 240-row raster.
  const int content_h = v2_display_fullscreen ? v2_display_fullscreen : 240;
  v2_ui_draw(tempDrawBuffer_v2, RENDER_WIDTH_V2, content_h, myFormat_v2);   // UX stage 3 overlay
  // debug: V2_UI_SHOT=<path.ppm> dumps the presented frame once while the
  // options menu is open (the overlay lives only in this 32-bit buffer)
  {
      static int shot = -1; static const char* sp = nullptr;
      if (shot < 0) { sp = dbg::var("V2_UI_SHOT"); shot = (sp && *sp) ? 0 : 2; }
      if (shot == 0 && v2_ui_menu_open.load()) {
          FILE* f = fopen(sp, "wb");
          if (f) {
              fprintf(f, "P6\n%d %d\n255\n", RENDER_WIDTH_V2, RENDER_HEIGHT_V2);
              for (int i = 0; i < RENDER_WIDTH_V2 * RENDER_HEIGHT_V2; i++) {
                  Uint8 r, g, b, a; SDL_GetRGBA(tempDrawBuffer_v2[i], myFormat_v2, &r, &g, &b, &a);
                  fputc(r, f); fputc(g, f); fputc(b, f);
              }
              fclose(f); shot = 1;
          }
      }
  }
  v2_present_frame(SCREEN_HEIGHT_V2);   // TRIAL (not committed): constant 240-row canvas, content unstretched
}

namespace {

// ============================================================================
// Экранное управление (Android): виртуальный геймпад и экранная клавиатура
// рисуются поверх кадра средствами SDL_Renderer. Каждый палец ведётся по
// fingerId; кнопки действий идут тем же путём, что и геймпад (биты действий:
// запись/повтор, lockstep, фронт нажатия и удерживаемое слово), а Menu (F1),
// YES/NO и клавиши пароля синтезируют события клавиатуры и проходят через
// тот же обработчик, что и настоящие клавиши. При открытом меню F1 стрелки
// и A/B работают как навигация меню; экранная клавиатура при этом закрыта.
// ============================================================================

// Одно событие клавиатуры после того, как меню настроек получило свой шанс:
// запись ввода, lockstep, карта клавиш и INT9 видят синтетическую клавишу
// ровно так же, как настоящую. Настоящий цикл событий зовёт это для каждого
// опрошенного нажатия/отпускания; экранное управление — из touch_emit_key.
void v2_presenter_key_event(const SDL_Event& event) {
    // F11 = переключение полноэкранного режима (до карты клавиш).
    if (event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_F11) {
        Uint32 wf = SDL_GetWindowFlags(myWindow_v2);
        SDL_SetWindowFullscreen(myWindow_v2,
            (wf & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
        return;
    }
    if (v2_net_active()) { v2_input_net_capture(&event); return; }
    uint16_t key_val = 0, spec_off = 0;
    v2_keymap_lookup_sdl(event.key.keysym.sym, &key_val, &spec_off);
    key_val = v2_input_bits_mask(key_val);
    if (event.type == SDL_KEYDOWN) {
        sdl_int9_note_keydown(event.key.keysym.scancode);
        if (key_val && !event.key.repeat)
            sdl_input_press_edges.fetch_or(key_val, std::memory_order_relaxed);
        input_keys |= key_val; input_keys_v2 |= key_val;
    } else {
        input_keys &= (uint16_t)~key_val; input_keys_v2 &= (uint16_t)~key_val;
    }
    if (spec_off) sdl_spec_key_event(spec_off, event.type == SDL_KEYDOWN);
}

// Биты игровых действий с экранного геймпада: тот же путь, которым идут кнопки
// настоящего контроллера (токены записи, захват lockstep, фронт нажатия и
// удерживаемое слово). Геймпады игроков 2..3 остаются в ветке контроллеров.
void v2_presenter_apply_action(uint16_t bits, bool down) {
    if (!bits) return;
    v2_input_record_bits(0, bits, down ? 1 : 0);
    if (v2_net_active()) { v2_input_net_capture_bits(bits, down ? 1 : 0); return; }
    if (down) {
        sdl_input_press_edges.fetch_or(bits, std::memory_order_relaxed);
        input_keys |= bits; input_keys_v2 |= bits;
    } else {
        input_keys &= (uint16_t)~bits; input_keys_v2 &= (uint16_t)~bits;
    }
}

enum TouchKind { TK_NONE = 0, TK_BITS, TK_KEY, TK_TOGGLE_KB };
enum TouchStyle { TS_NEUTRAL = 0, TS_DPAD, TS_A, TS_B, TS_X, TS_Y, TS_KB, TS_KB_SPECIAL, TS_YES, TS_NO, TS_MENU, TS_SMALL, TS_PANEL };
enum TouchShape { TSH_ROUND = 0, TSH_RECT, TSH_CHAMFER };

struct TouchControl {
    SDL_Rect r;
    int kind;
    uint16_t bits;        // TK_BITS: биты игрового действия
    SDL_Keycode sym;      // TK_KEY: синтезируемая клавиша
    SDL_Keycode nav_sym;  // при открытом меню: клавиша навигации (0 — ничего)
    const char* label;
    int style;
    int shape;              // TSH_ROUND / TSH_RECT / TSH_CHAMFER
    unsigned char chamfer;  // биты внешних углов крестовины: 1 TL, 2 TR, 4 BL, 8 BR
};

struct TouchFinger {
    SDL_FingerID id;
    bool active;
    bool suppressed;      // игнорируется до отпускания (меню/клавиатура сменились или палец вне кнопок)
    int control;
    uint16_t held_bits;
    SDL_Keycode held_sym;
};

const int TOUCH_MAX_FINGERS = 10;
const int TOUCH_MAX_CONTROLS = 64;
TouchFinger g_touch_fingers[TOUCH_MAX_FINGERS];
int g_touch_bit_ref[16];
std::unordered_map<int, int> g_touch_key_ref;
bool g_touch_kb_open = false;
bool g_touch_prev_menu = false;
bool g_touch_started = false;

const char* const kTouchLetters[26] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"
};
const char* const kTouchDigits[10] = { "0", "1", "2", "3", "4", "5", "6", "7", "8", "9" };

// На Android управление включено всегда; настольные сборки компилируют тот же код, но не
// показывают его (у них нет сенсорного ввода).
bool v2_touch_enabled(void) {
#ifdef __ANDROID__
    return true;
#else
    return false;
#endif
}

// Пользовательский масштаб сенсорного интерфейса: лаунчер пишет его в
// filesDir/game/touch_scale.cfg (игра уже работает в этом каталоге). Файл
// перечитывается раз в полсекунды, поэтому новое значение применяется и к
// уже запущенному процессу игры после возврата из лаунчера.
float touch_scale_get(void) {
    static float scale = -1.0f;
    static Uint32 last = 0;
    static bool init = false;
    const Uint32 now = SDL_GetTicks();
    if (!init || (Uint32)(now - last) >= 500) {
        init = true;
        last = now;
        float v = 1.0f;
        if (FILE* f = fopen("touch_scale.cfg", "r")) {
            if (fscanf(f, "%f", &v) != 1) v = 1.0f;
            fclose(f);
        }
        if (!(v >= 0.75f)) v = 0.75f;
        if (v > 2.0f) v = 2.0f;
        if (v != scale) {
            v2_log(Log::Input, "V2-TOUCH: scale %.2f\n", v);
            scale = v;
        }
    }
    return scale < 0.0f ? 1.0f : scale;
}

float touch_unit(int W, int H) {
    float u = (float)W / 1920.0f, uh = (float)H / 1080.0f;
    if (uh < u) u = uh;
    if (u < 0.2f) u = 0.2f;
    u *= touch_scale_get();
    if (u < 0.15f) u = 0.15f;
    if (u > 6.0f) u = 6.0f;
    return u;
}

SDL_Rect touch_rect(float x, float y, float w, float h, float u) {
    SDL_Rect r;
    r.x = (int)(x * u + 0.5f); r.y = (int)(y * u + 0.5f);
    r.w = (int)(w * u + 0.5f); r.h = (int)(h * u + 0.5f);
    return r;
}

struct TouchSkin {
    Uint8 r, g, b, a;       // заливка
    Uint8 pr, pg, pb, pa;   // заливка нажатой кнопки
    Uint8 br, bg, bb, ba;   // рамка
    Uint8 tr, tg, tb;       // текст
};

TouchSkin touch_skin(int style, bool pressed) {
    TouchSkin s;
    switch (style) {
    case TS_A:         s = {35,140,70,170, 70,210,110,235, 180,255,200,180, 255,255,255}; break;
    case TS_B:         s = {170,45,45,170, 235,80,80,235, 255,190,190,180, 255,255,255}; break;
    case TS_X:         s = {40,85,170,170, 80,140,230,235, 190,210,255,180, 255,255,255}; break;
    case TS_Y:         s = {190,155,30,180, 245,210,60,240, 255,235,160,190, 15,15,15}; break;
    case TS_KB:        s = {48,54,64,225, 95,140,205,245, 110,120,135,210, 255,255,255}; break;
    case TS_KB_SPECIAL:s = {64,70,82,230, 110,150,210,245, 130,140,155,210, 255,255,255}; break;
    case TS_YES:       s = {35,120,60,170, 70,190,100,235, 180,255,200,180, 255,255,255}; break;
    case TS_NO:        s = {140,40,40,170, 210,70,70,235, 255,190,190,180, 255,255,255}; break;
    case TS_MENU:      s = {75,65,120,180, 130,110,200,240, 190,180,255,190, 255,255,255}; break;
    case TS_SMALL:     s = {44,48,58,170, 90,120,160,220, 180,190,205,170, 255,255,255}; break;
    case TS_PANEL:     s = {8,10,14,215, 8,10,14,215, 90,100,115,220, 255,255,255}; break;
    case TS_DPAD:
    case TS_NEUTRAL:
    default:           s = {28,32,40,150, 80,110,160,210, 200,210,225,170, 245,245,245}; break;
    }
    if (pressed) { s.r = s.pr; s.g = s.pg; s.b = s.pb; s.a = s.pa; }
    return s;
}

// Глифы: 5x7 из общего шрифта интерфейса плюс две стрелки вверх/вниз (1/2) —
// у шрифта есть только '<' и '>'. Каждый глиф 5 столбцов, шаг 6.
bool touch_glyph(uint32_t cp, const char* rows[7]) {
    if (cp == 1) {
        static const char* const up[7] = { "  #  ", " ### ", "#####", "  #  ", "  #  ", "  #  ", "  #  " };
        for (int i = 0; i < 7; ++i) rows[i] = up[i];
        return true;
    }
    if (cp == 2) {
        static const char* const dn[7] = { "  #  ", "  #  ", "  #  ", "  #  ", "#####", " ### ", "  #  " };
        for (int i = 0; i < 7; ++i) rows[i] = dn[i];
        return true;
    }
    const uitext::UiGlyph* g = uitext::glyph(cp);
    if (!g) return false;
    for (int i = 0; i < 7; ++i) rows[i] = g->rows[i];
    return true;
}

struct TouchText {
    std::string text;
    int scale;
    Uint32 rgba;
    SDL_Texture* tex;
    int w, h;
};
std::vector<TouchText> g_touch_texts;

// Текст метки — маленькая RGBA-текстура, кэшируется по строке, масштабу и цвету.
SDL_Texture* touch_text_texture(SDL_Renderer* r, const char* s, int scale, int cr, int cg, int cb,
                                int* out_w, int* out_h) {
    const Uint32 rgba = ((Uint32)cr << 24) | ((Uint32)cg << 16) | ((Uint32)cb << 8) | 0xFFu;
    for (size_t i = 0; i < g_touch_texts.size(); ++i) {
        const TouchText& t = g_touch_texts[i];
        if (t.scale == scale && t.rgba == rgba && t.text == s) {
            *out_w = t.w; *out_h = t.h;
            return t.tex;
        }
    }
    const int n = uitext::utf8_width(s);
    const int tw = (n * 6 - 1) * scale, th = 7 * scale;
    if (tw <= 0 || th <= 0) return nullptr;
    std::vector<Uint32> px((size_t)tw * th, 0);
    int penx = 0;
    for (const char* p = s; *p;) {
        const uint32_t cp = uitext::utf8_next(p);
        const char* rows[7];
        if (touch_glyph(cp, rows)) {
            for (int gy = 0; gy < 7; ++gy)
                for (int gx = 0; gx < 5; ++gx)
                    if (rows[gy][gx] == '#')
                        for (int sy = 0; sy < scale; ++sy)
                            for (int sx = 0; sx < scale; ++sx)
                                px[(size_t)(gy * scale + sy) * tw + penx + gx * scale + sx] = rgba;
        }
        penx += 6 * scale;
    }
    SDL_Texture* tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, tw, th);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(tex, NULL, px.data(), tw * (int)sizeof(Uint32));
    TouchText t;
    t.text = s; t.scale = scale; t.rgba = rgba; t.tex = tex; t.w = tw; t.h = th;
    g_touch_texts.push_back(t);
    *out_w = tw; *out_h = th;
    return tex;
}

int touch_fit_scale(const char* label, int w, int h, int pad, int cap) {
    const int n = uitext::utf8_width(label);
    const int uw = n * 6 - 1;
    const int sx = (w - 2 * pad) / (uw > 0 ? uw : 1);
    const int sy = (h - 2 * pad) / 7;
    int s = sx < sy ? sx : sy;
    if (s > cap) s = cap;
    if (s < 1) s = 1;
    return s;
}

struct TouchShapeTex {
    int w, h, shape, radius, chamfer, mask, border, style;
    bool pressed;
    SDL_Texture* tex;
};
std::vector<TouchShapeTex> g_touch_shapes;

// Точка внутри формы кнопки: скруглённый прямоугольник (radius > 0), срезанные
// углы (mask != 0) или обычный прямоугольник. Координаты локальные, (0,0) — левый верх.
bool touch_inside_shape(float x, float y, float w, float h, float radius, float chamfer, unsigned mask) {
    if (x < 0.0f || y < 0.0f || x >= w || y >= h) return false;
    if (radius > 0.0f) {
        float qx = x - w * 0.5f; if (qx < 0.0f) qx = -qx; qx -= (w * 0.5f - radius); if (qx < 0.0f) qx = 0.0f;
        float qy = y - h * 0.5f; if (qy < 0.0f) qy = -qy; qy -= (h * 0.5f - radius); if (qy < 0.0f) qy = 0.0f;
        if (qx * qx + qy * qy > radius * radius) return false;
    }
    if (chamfer > 0.0f && mask) {
        if ((mask & 1) && x + y < chamfer) return false;
        if ((mask & 2) && (w - x) + y < chamfer) return false;
        if ((mask & 4) && x + (h - y) < chamfer) return false;
        if ((mask & 8) && (w - x) + (h - y) < chamfer) return false;
    }
    return true;
}

// Фон и рамка кнопки — маленькая RGBA-текстура: форма рисуется программно с 2×2
// субпикселями на пиксель (сглаженные края), затем масштабируется 1:1 в окно.
// Кэш ключуется размером, формой, стилем, нажатием и толщиной рамки.
SDL_Texture* touch_shape_texture(SDL_Renderer* r, const TouchControl& c, bool pressed, float u) {
    const int w = c.r.w, h = c.r.h;
    if (w <= 0 || h <= 0) return nullptr;
    const int minwh = w < h ? w : h;
    int radius = 0, chamfer = 0, mask = 0;
    if (c.shape == TSH_ROUND) {
        radius = (int)(minwh * 0.22f + 0.5f);
        if (radius < 1) radius = 1;
        if (radius * 2 > minwh) radius = minwh / 2;
    } else if (c.shape == TSH_CHAMFER) {
        chamfer = (int)(minwh * 0.16f + 0.5f);
        if (chamfer < 1) chamfer = 1;
        mask = c.chamfer;
    }
    int border = (int)(2.0f * u + 0.5f);
    if (border < 1) border = 1;
    for (size_t i = 0; i < g_touch_shapes.size(); ++i) {
        const TouchShapeTex& t = g_touch_shapes[i];
        if (t.w == w && t.h == h && t.shape == c.shape && t.radius == radius && t.chamfer == chamfer &&
            t.mask == mask && t.border == border && t.style == c.style && t.pressed == pressed)
            return t.tex;
    }
    const TouchSkin sk = touch_skin(c.style, pressed);
    std::vector<Uint32> px((size_t)w * h, 0);
    const float fr = sk.r, fg = sk.g, fb = sk.b, fa = sk.a / 255.0f;
    const float br = sk.br, bg = sk.bg, bb = sk.bb, ba = sk.ba / 255.0f;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int out_n = 0, in_n = 0;
            for (int sy = 0; sy < 2; ++sy) {
                for (int sx = 0; sx < 2; ++sx) {
                    const float px_ = (float)x + (sx ? 0.75f : 0.25f);
                    const float py_ = (float)y + (sy ? 0.75f : 0.25f);
                    if (touch_inside_shape(px_, py_, (float)w, (float)h, (float)radius, (float)chamfer, (unsigned)mask)) {
                        out_n++;
                        const float ir = radius > border ? (float)(radius - border) : 0.0f;
                        const float ic = chamfer > border ? (float)(chamfer - border) : 0.0f;
                        if (touch_inside_shape(px_ - border, py_ - border, (float)(w - 2 * border),
                                               (float)(h - 2 * border), ir, ic, (unsigned)mask))
                            in_n++;
                    }
                }
            }
            if (!out_n) continue;
            const float oc = out_n * 0.25f, ic = in_n * 0.25f;
            const float fa_c = fa * ic, ba_c = ba * (oc - ic);
            const float a = fa_c + ba_c;
            if (a <= 0.0f) continue;
            const float rr = (fr * fa_c + br * ba_c) / a;
            const float gg = (fg * fa_c + bg * ba_c) / a;
            const float bl = (fb * fa_c + bb * ba_c) / a;
            const Uint32 R = (Uint32)(rr + 0.5f), G = (Uint32)(gg + 0.5f), B = (Uint32)(bl + 0.5f);
            const Uint32 A = (Uint32)(a * 255.0f + 0.5f);
            px[(size_t)y * w + x] = (R << 24) | (G << 16) | (B << 8) | A;
        }
    }
    SDL_Texture* tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) return nullptr;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(tex, NULL, px.data(), w * (int)sizeof(Uint32));
    TouchShapeTex t;
    t.w = w; t.h = h; t.shape = c.shape; t.radius = radius; t.chamfer = chamfer; t.mask = mask;
    t.border = border; t.style = c.style; t.pressed = pressed; t.tex = tex;
    g_touch_shapes.push_back(t);
    return tex;
}

// Размер окна или масштаб изменились — старые текстуры форм и надписей больше не нужны.
int g_touch_cache_w = -1, g_touch_cache_h = -1, g_touch_cache_scale = -1;
void touch_cache_check(int W, int H) {
    const int scale = (int)(touch_scale_get() * 100.0f + 0.5f);
    if (W == g_touch_cache_w && H == g_touch_cache_h && scale == g_touch_cache_scale) return;
    for (size_t i = 0; i < g_touch_shapes.size(); ++i)
        if (g_touch_shapes[i].tex) SDL_DestroyTexture(g_touch_shapes[i].tex);
    g_touch_shapes.clear();
    for (size_t i = 0; i < g_touch_texts.size(); ++i)
        if (g_touch_texts[i].tex) SDL_DestroyTexture(g_touch_texts[i].tex);
    g_touch_texts.clear();
    g_touch_cache_w = W; g_touch_cache_h = H; g_touch_cache_scale = scale;
}

// Раскладка в базовых единицах 1920x1080, привязанных к краям окна и умноженных на u.
// Это позволяет кнопкам оставаться в боковых полях 4:3-картинки на широком экране.
int touch_layout(int W, int H, bool kb_open, TouchControl* out, int cap) {
    const float u = touch_unit(W, H);
    const float bw = (float)W / u, bh = (float)H / u;
    int n = 0;
    auto add = [&](float x, float y, float w, float h, int kind, uint16_t bits,
                   SDL_Keycode sym, SDL_Keycode nav, const char* label, int style) -> int {
        if (n >= cap) return -1;
        const int idx = n++;
        TouchControl& c = out[idx];
        c.r = touch_rect(x, y, w, h, u);
        c.kind = kind; c.bits = bits; c.sym = sym; c.nav_sym = nav; c.label = label; c.style = style;
        c.shape = TSH_ROUND; c.chamfer = 0;
        return idx;
    };

    if (kb_open) {
        const float x0 = (bw - 900.0f) * 0.5f, y0 = bh - 368.0f;
        add(x0, y0, 900.0f, 352.0f, TK_NONE, 0, 0, 0, nullptr, TS_PANEL);
        static const char* const digits = "1234567890";
        for (int i = 0; i < 10; ++i) {
            const char c = digits[i];
            add(x0 + 23.0f + i * 86.0f, y0 + 20.0f, 80.0f, 56.0f, TK_KEY, 0,
                (SDL_Keycode)c, 0, kTouchDigits[c - '0'], TS_KB);
        }
        static const char* const qrow = "QWERTYUIOP";
        for (int i = 0; i < 10; ++i) {
            const char c = qrow[i];
            add(x0 + 23.0f + i * 86.0f, y0 + 84.0f, 80.0f, 56.0f, TK_KEY, 0,
                (SDL_Keycode)(c - 'A' + 'a'), 0, kTouchLetters[c - 'A'], TS_KB);
        }
        static const char* const arow = "ASDFGHJKL";
        for (int i = 0; i < 9; ++i) {
            const char c = arow[i];
            add(x0 + 66.0f + i * 86.0f, y0 + 148.0f, 80.0f, 56.0f, TK_KEY, 0,
                (SDL_Keycode)(c - 'A' + 'a'), 0, kTouchLetters[c - 'A'], TS_KB);
        }
        static const char* const zrow = "ZXCVBNM";
        for (int i = 0; i < 7; ++i) {
            const char c = zrow[i];
            add(x0 + 69.0f + i * 86.0f, y0 + 212.0f, 80.0f, 56.0f, TK_KEY, 0,
                (SDL_Keycode)(c - 'A' + 'a'), 0, kTouchLetters[c - 'A'], TS_KB);
        }
        add(x0 + 671.0f, y0 + 212.0f, 160.0f, 56.0f, TK_KEY, 0, SDLK_BACKSPACE, 0, "DEL", TS_KB_SPECIAL);
        add(x0 + 244.0f, y0 + 276.0f, 200.0f, 56.0f, TK_KEY, 0, SDLK_RETURN, 0, "ENTER", TS_KB_SPECIAL);
        add(x0 + 456.0f, y0 + 276.0f, 200.0f, 56.0f, TK_TOGGLE_KB, 0, 0, 0, "CLOSE", TS_NO);
        return n;
    }

    const float dx = 6.0f, dy = bh - 244.0f;
    const float ax = bw - 240.0f, ay = bh - 276.0f;
    const float rx = bw - 237.0f, rx2 = bw - 117.0f;

    // Левая полоса: LB/RB — прямо над крестовиной.
    add(3.0f, dy - 64.0f, 114.0f, 56.0f, TK_BITS, 0x20, 0, 0, "LB", TS_SMALL);
    add(123.0f, dy - 64.0f, 114.0f, 56.0f, TK_BITS, 0x10, 0, 0, "RB", TS_SMALL);
    // Крестовина: у каждой кнопки срезаны её внешние углы, внутренние остаются квадратными.
    int idx = add(dx + 78.0f, dy, 72.0f, 72.0f, TK_BITS, 0x800, 0, SDLK_UP, "\x01", TS_DPAD);
    if (idx >= 0) { out[idx].shape = TSH_CHAMFER; out[idx].chamfer = 1 | 2; }
    idx = add(dx, dy + 78.0f, 72.0f, 72.0f, TK_BITS, 0x200, 0, SDLK_LEFT, "<", TS_DPAD);
    if (idx >= 0) { out[idx].shape = TSH_CHAMFER; out[idx].chamfer = 1 | 4; }
    idx = add(dx + 156.0f, dy + 78.0f, 72.0f, 72.0f, TK_BITS, 0x100, 0, SDLK_RIGHT, ">", TS_DPAD);
    if (idx >= 0) { out[idx].shape = TSH_CHAMFER; out[idx].chamfer = 2 | 8; }
    idx = add(dx + 78.0f, dy + 156.0f, 72.0f, 72.0f, TK_BITS, 0x400, 0, SDLK_DOWN, "\x02", TS_DPAD);
    if (idx >= 0) { out[idx].shape = TSH_CHAMFER; out[idx].chamfer = 4 | 8; }

    // Верхний правый блок: START/SELECT и MENU/ABC — прямоугольные, высотой с кнопки действий (84).
    idx = add(rx, 20.0f, 114.0f, 84.0f, TK_BITS, 0x1000, 0, 0, "START", TS_SMALL);
    if (idx >= 0) out[idx].shape = TSH_RECT;
    idx = add(rx2, 20.0f, 114.0f, 84.0f, TK_BITS, 0x2000, 0, 0, "SELECT", TS_SMALL);
    if (idx >= 0) out[idx].shape = TSH_RECT;
    idx = add(rx, 110.0f, 114.0f, 84.0f, TK_KEY, 0, SDLK_F1, 0, "MENU", TS_MENU);
    if (idx >= 0) out[idx].shape = TSH_RECT;
    idx = add(rx2, 110.0f, 114.0f, 84.0f, TK_TOGGLE_KB, 0, 0, 0, "ABC", TS_SMALL);
    if (idx >= 0) out[idx].shape = TSH_RECT;

    // YES/NO — прямо над кнопками действий.
    add(rx, ay - 64.0f, 114.0f, 56.0f, TK_KEY, 0, SDLK_y, 0, "YES", TS_YES);
    add(rx2, ay - 64.0f, 114.0f, 56.0f, TK_KEY, 0, SDLK_n, 0, "NO", TS_NO);
    // A/B/X/Y скруглены, как и остальные кнопки вне верхнего правого блока.
    add(ax + 78.0f, ay, 84.0f, 84.0f, TK_BITS, 0x40, 0, 0, "Y", TS_Y);
    add(ax, ay + 88.0f, 84.0f, 84.0f, TK_BITS, 0x80, 0, 0, "X", TS_X);
    add(ax + 156.0f, ay + 88.0f, 84.0f, 84.0f, TK_BITS, 0x4000, 0, SDLK_ESCAPE, "B", TS_B);
    add(ax + 78.0f, ay + 176.0f, 84.0f, 84.0f, TK_BITS, 0x8000, 0, SDLK_RETURN, "A", TS_A);
    return n;
}

int touch_hit(const TouchControl* c, int n, int x, int y) {
    for (int i = n - 1; i >= 0; --i) {
        if (c[i].kind == TK_NONE) continue;
        if (x >= c[i].r.x && x < c[i].r.x + c[i].r.w && y >= c[i].r.y && y < c[i].r.y + c[i].r.h)
            return i;
    }
    return -1;
}

void touch_emit_key(SDL_Keycode sym, bool down);
void touch_emit_bits(uint16_t bits, bool down);

void touch_bit_add(uint16_t bits) {
    for (int b = 0; b < 16; ++b) {
        const uint16_t bit = (uint16_t)(1u << b);
        if (!(bits & bit)) continue;
        if (g_touch_bit_ref[b]++ == 0) touch_emit_bits(bit, true);
    }
}

void touch_bit_remove(uint16_t bits) {
    for (int b = 0; b < 16; ++b) {
        const uint16_t bit = (uint16_t)(1u << b);
        if (!(bits & bit)) continue;
        if (g_touch_bit_ref[b] <= 0) continue;
        g_touch_bit_ref[b]--;
        if (g_touch_bit_ref[b] == 0) touch_emit_bits(bit, false);
    }
}

void touch_key_add(SDL_Keycode sym) {
    int& refs = g_touch_key_ref[(int)sym];
    if (refs++ == 0) touch_emit_key(sym, true);
}

void touch_key_remove(SDL_Keycode sym) {
    std::unordered_map<int, int>::iterator it = g_touch_key_ref.find((int)sym);
    if (it == g_touch_key_ref.end() || it->second <= 0) return;
    if (--it->second == 0) {
        g_touch_key_ref.erase(it);
        touch_emit_key(sym, false);
    }
}

void touch_emit_bits(uint16_t bits, bool down) {
    v2_presenter_apply_action(bits, down);
}

// Синтетическая клавиша: запись ввода (если идёт запись), меню настроек, затем тот же путь,
// что у настоящего события клавиатуры (включая захват lockstep внутри v2_presenter_key_event).
void touch_emit_key(SDL_Keycode sym, bool down) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.timestamp = SDL_GetTicks();
    ev.key.windowID = myWindow_v2 ? SDL_GetWindowID(myWindow_v2) : 0;
    ev.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    ev.key.repeat = 0;
    ev.key.keysym.scancode = SDL_GetScancodeFromKey(sym);
    ev.key.keysym.sym = sym;
    v2_input_record_synthetic_key(&ev);
    if (v2_ui_handle_event(&ev)) {
        if (v2_ui_menu_open.load()) { input_keys = 0; input_keys_v2 = 0; v2_coop_clear_held(); }
        return;
    }
    v2_presenter_key_event(ev);
}

void touch_finger_release_effect(TouchFinger& f) {
    if (f.held_bits) {
        const uint16_t bits = f.held_bits;
        f.held_bits = 0;
        touch_bit_remove(bits);
    }
    if (f.held_sym) {
        const SDL_Keycode sym = f.held_sym;
        f.held_sym = 0;
        touch_key_remove(sym);
    }
}

void touch_cancel_all(void) {
    for (int i = 0; i < TOUCH_MAX_FINGERS; ++i) {
        TouchFinger& f = g_touch_fingers[i];
        if (!f.active) continue;
        touch_finger_release_effect(f);
        f.suppressed = true;
        f.control = -1;
    }
}

// Android app pause: forget every held finger and key without sending input — the game thread clears the
// input words itself while it parks. On resume the controls start clean.
void touch_clear_all_state(void) {
    for (int i = 0; i < TOUCH_MAX_FINGERS; ++i) {
        TouchFinger& f = g_touch_fingers[i];
        f.active = false; f.suppressed = false; f.control = -1; f.held_bits = 0; f.held_sym = 0;
    }
    for (int i = 0; i < 16; ++i) g_touch_bit_ref[i] = 0;
    g_touch_key_ref.clear();
    g_touch_kb_open = false;
    g_touch_prev_menu = v2_ui_menu_open.load();
    g_touch_started = true;
}

TouchFinger* touch_find_finger(SDL_FingerID id, bool create) {
    for (int i = 0; i < TOUCH_MAX_FINGERS; ++i)
        if (g_touch_fingers[i].active && g_touch_fingers[i].id == id) return &g_touch_fingers[i];
    if (!create) return nullptr;
    for (int i = 0; i < TOUCH_MAX_FINGERS; ++i) {
        if (g_touch_fingers[i].active) continue;
        TouchFinger& f = g_touch_fingers[i];
        f.id = id; f.active = true; f.suppressed = false; f.control = -1;
        f.held_bits = 0; f.held_sym = 0;
        return &f;
    }
    return nullptr;
}

void touch_finger_press(TouchFinger& f, const TouchControl& c, int index, bool allow_toggle) {
    f.control = index;
    if (f.suppressed) return;
    const bool menu = v2_ui_menu_open.load();
    if (c.kind == TK_BITS) {
        if (menu) {
            if (c.nav_sym) {
                f.held_sym = c.nav_sym;
                touch_key_add(c.nav_sym);
            } else {
                f.suppressed = true;
                f.control = -1;
            }
        } else {
            f.held_bits = c.bits;
            touch_bit_add(c.bits);
        }
    } else if (c.kind == TK_KEY) {
        if (menu && c.sym != SDLK_F1) {
            f.suppressed = true;
            f.control = -1;
            return;
        }
        f.held_sym = c.sym;
        touch_key_add(c.sym);
    } else if (c.kind == TK_TOGGLE_KB) {
        if (menu || !allow_toggle) {
            f.suppressed = true;
            f.control = -1;
            return;
        }
        touch_cancel_all();
        g_touch_kb_open = !g_touch_kb_open;
        f.suppressed = true;
        f.control = -1;
    }
}

// Меню могло открыться/закрыться настоящей клавишей, геймпадом R3 или само; тогда все
// удерживаемые пальцами воздействия снимаются, а пальцы ждут отпускания (ничего не залипает).
void touch_sync_menu(void) {
    const bool menu = v2_ui_menu_open.load();
    if (!g_touch_started) {
        g_touch_prev_menu = menu;
        g_touch_started = true;
        return;
    }
    if (menu == g_touch_prev_menu) return;
    if (menu) g_touch_kb_open = false;
    touch_cancel_all();
    g_touch_prev_menu = menu;
}

void v2_touch_tick(void) {
    if (!v2_touch_enabled()) return;
    touch_sync_menu();
}

void v2_touch_handle_event(const SDL_Event* event) {
    if (!v2_touch_enabled() || !event) return;
    if (event->type != SDL_FINGERDOWN && event->type != SDL_FINGERMOTION && event->type != SDL_FINGERUP)
        return;
    if (!myRenderer_v2) return;
    if (myWindow_v2 && event->tfinger.windowID != 0 &&
        event->tfinger.windowID != SDL_GetWindowID(myWindow_v2)) return;
    int W = 0, H = 0;
    if (SDL_GetRendererOutputSize(myRenderer_v2, &W, &H) != 0 || W <= 0 || H <= 0) return;
    touch_sync_menu();

    const float fx = event->tfinger.x * (float)W, fy = event->tfinger.y * (float)H;
    const int px = (int)fx, py = (int)fy;
    const SDL_FingerID id = event->tfinger.fingerId;

    if (event->type == SDL_FINGERDOWN) {
        TouchFinger* f = touch_find_finger(id, true);
        if (!f) return;
        f->suppressed = false; f->control = -1; f->held_bits = 0; f->held_sym = 0;
        TouchControl cs[TOUCH_MAX_CONTROLS];
        const int n = touch_layout(W, H, g_touch_kb_open, cs, TOUCH_MAX_CONTROLS);
        const int hit = touch_hit(cs, n, px, py);
        if (hit >= 0) touch_finger_press(*f, cs[hit], hit, true);
        else f->suppressed = true;
    } else {
        TouchFinger* f = touch_find_finger(id, false);
        if (!f) return;
        if (event->type == SDL_FINGERUP) {
            touch_finger_release_effect(*f);
            f->active = false; f->suppressed = false; f->control = -1;
        } else if (!f->suppressed) {
            TouchControl cs[TOUCH_MAX_CONTROLS];
            const int n = touch_layout(W, H, g_touch_kb_open, cs, TOUCH_MAX_CONTROLS);
            int hit = touch_hit(cs, n, px, py);
            if (hit >= 0 && cs[hit].kind == TK_TOGGLE_KB) hit = -1;   // переключатель срабатывает только на касании
            if (hit != f->control) {
                touch_finger_release_effect(*f);
                f->control = hit;
                if (hit >= 0) touch_finger_press(*f, cs[hit], hit, false);
            }
        }
    }
    touch_sync_menu();
}

bool touch_control_down(int index) {
    for (int i = 0; i < TOUCH_MAX_FINGERS; ++i) {
        const TouchFinger& f = g_touch_fingers[i];
        if (f.active && !f.suppressed && f.control == index && (f.held_bits || f.held_sym)) return true;
    }
    return false;
}

void touch_draw_label(SDL_Renderer* r, const SDL_Rect& box, const char* label, const TouchSkin& sk, float u) {
    if (!label || !*label) return;
    int pad = (int)(8.0f * u + 0.5f);
    if (pad < 4) pad = 4;
    const int scale = touch_fit_scale(label, box.w, box.h, pad, 8);
    int tw = 0, th = 0;
    SDL_Texture* tex = touch_text_texture(r, label, scale, sk.tr, sk.tg, sk.tb, &tw, &th);
    if (!tex) return;
    SDL_Rect dst = { box.x + (box.w - tw) / 2, box.y + (box.h - th) / 2, tw, th };
    SDL_RenderCopy(r, tex, NULL, &dst);
}

void v2_touch_draw(SDL_Renderer* renderer) {
    if (!v2_touch_enabled() || !renderer) return;
    int W = 0, H = 0;
    if (SDL_GetRendererOutputSize(renderer, &W, &H) != 0 || W <= 0 || H <= 0) return;
    touch_cache_check(W, H);
    TouchControl cs[TOUCH_MAX_CONTROLS];
    const int n = touch_layout(W, H, g_touch_kb_open, cs, TOUCH_MAX_CONTROLS);
    const float u = touch_unit(W, H);
    Uint8 pr = 0, pg = 0, pb = 0, pa = 255;
    SDL_GetRenderDrawColor(renderer, &pr, &pg, &pb, &pa);
    SDL_BlendMode prev_blend = SDL_BLENDMODE_NONE;
    SDL_GetRenderDrawBlendMode(renderer, &prev_blend);
    SDL_RenderSetClipRect(renderer, NULL);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    int border = (int)(2.0f * u + 0.5f);
    if (border < 1) border = 1;
    for (int i = 0; i < n; ++i) {
        const TouchControl& c = cs[i];
        const bool pressed = touch_control_down(i);
        const TouchSkin sk = touch_skin(c.style, pressed);
        if (c.style == TS_PANEL) {
            SDL_SetRenderDrawColor(renderer, sk.r, sk.g, sk.b, sk.a);
            SDL_RenderFillRect(renderer, &c.r);
            SDL_SetRenderDrawColor(renderer, sk.br, sk.bg, sk.bb, sk.ba);
            for (int k = 0; k < border; ++k) {
                SDL_Rect b = { c.r.x + k, c.r.y + k, c.r.w - 2 * k, c.r.h - 2 * k };
                if (b.w > 0 && b.h > 0) SDL_RenderDrawRect(renderer, &b);
            }
            continue;
        }
        SDL_Texture* shape = touch_shape_texture(renderer, c, pressed, u);
        if (shape) {
            SDL_RenderCopy(renderer, shape, NULL, &c.r);
        } else {
            SDL_SetRenderDrawColor(renderer, sk.r, sk.g, sk.b, sk.a);
            SDL_RenderFillRect(renderer, &c.r);
            SDL_SetRenderDrawColor(renderer, sk.br, sk.bg, sk.bb, sk.ba);
            for (int k = 0; k < border; ++k) {
                SDL_Rect b = { c.r.x + k, c.r.y + k, c.r.w - 2 * k, c.r.h - 2 * k };
                if (b.w > 0 && b.h > 0) SDL_RenderDrawRect(renderer, &b);
            }
        }
        if (c.label && c.label[0])
            touch_draw_label(renderer, c.r, c.label, sk, u);
    }
    SDL_SetRenderDrawColor(renderer, pr, pg, pb, pa);
    SDL_SetRenderDrawBlendMode(renderer, prev_blend);
}

}  // namespace

std::thread render_thread_v2;
namespace {
void* g_presenter_state = nullptr;   // the state handed to render_callback_v2 by every iteration
}  // namespace

// The presenter in three parts (2026-09-15): the window and the renderer, one iteration, the
// loop — the test build runs all three on its render thread (render_thread_proc_v2 below), the
// game build on the MAIN thread (v2_main.cpp: the events and the presentation belong to the
// main thread, the simulation to its own thread), and the lockstep lobby's wait spins one
// iteration at a time (v2_net_idle_hook) so the window lives while the host waits.
void v2_presenter_init(void* _state)
{
  g_presenter_state = _state;
  if (v2_touch_enabled()) {
      // Android: fingers belong to the touch overlay — no synthetic mouse events from touches.
      SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
      v2_log_out(Log::Input, "V2-TOUCH: on-screen controls enabled\n");
  }
  // myDrawInfo_v2 is allocated in render_init_v2() on the game thread BEFORE this
  // detached thread starts. It doubles as the "v2 mirror enabled" gate
  // (`if (myDrawInfo_v2)` throughout seg000); calloc'ing it here raced both the
  // game thread's first drawPixel (NULL deref @ f0) AND v2 activation timing
  // (under load v2 could fail to start → false-pass with no verification).
  assert(myDrawInfo_v2);

  // Задержка чтобы первое окно успело инициализироваться
  v2_log_out(Log::Present, "render_v2: Starting initialization (after 200ms delay)...\n");
  SDL_Delay(200);
  
  // SDL уже инициализирован первым окном, но это безопасно
  if( SDL_Init( SDL_INIT_VIDEO ) < 0 )
  {
    v2_log_out(Log::Present, "SDL v2 could not initialize! SDL_Error: %s\n", SDL_GetError() );
  }
  
  v2_log_out(Log::Present, "render_v2: Creating window...\n");
  
  // Получаем размеры экрана для позиционирования в правый нижний угол
  SDL_DisplayMode display_mode;
  int window_width = SCREEN_WIDTH_V2 * SCREEN_SCALE_V2;
  int window_height = SCREEN_HEIGHT_V2 * SCREEN_SCALE_V2;
  if (const char* e = dbg::var("V2_WINDOW_SIZE")) {          // UX stage 9: WxH (presenter layout tests)
      int w = 0, h = 0;
      if (sscanf(e, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 200) { window_width = w; window_height = h; }
  }
  int pos_x, pos_y;
  
  if (SDL_GetCurrentDisplayMode(0, &display_mode) == 0) {
    // Успешно получили размеры экрана
    int screen_width = display_mode.w;
    int screen_height = display_mode.h;
    
    // Вычисляем позицию для правого нижнего угла
    pos_x = screen_width - window_width - 10;   // 10px отступ от края
    pos_y = screen_height - window_height - 50; // 50px отступ снизу (для панели задач)
    
    v2_log_out(Log::Present, "render_v2: Screen size: %dx%d, positioning at (%d, %d)\n", 
           screen_width, screen_height, pos_x, pos_y);
  } else {
    // Fallback: если не удалось получить размеры экрана
    v2_log_out(Log::Present, "render_v2: Could not get display mode, using fallback position\n");
    pos_x = 1270;  // Примерная позиция для 1920x1080
    pos_y = 670;
  }
  
  // Nearest-neighbor scaling so pixel art stays crisp at any window size
  // (also the SDL default, but pin it explicitly for portability).
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");

  // Создаем второе окно в правом нижнем углу (resizable, fullscreen via F11).
  myWindow_v2 = SDL_CreateWindow(
    "Lost Vikings - Test Renderer V2",
    pos_x, pos_y,
    window_width, window_height,
    SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE
  );

  if( myWindow_v2 == NULL )
  {
    v2_log_out(Log::Present, "Window v2 could not be created! SDL_Error: %s\n", SDL_GetError() );
  }
  else
  {
    v2_log_out(Log::Present, "render_v2: Window created successfully!\n");
    v2_log_out(Log::Present, "render_v2: Creating renderer...\n");
    // UX stage 9: present at the display's refresh (vsync) — the presenter
    // paces itself on SDL_RenderPresent then (v2_present_sleep skips its
    // sleep); the game tick keeps its own pacing (v2_main.cpp) and the
    // vsync-wait loop its own (v2_tick_sleep), so game speed is unchanged.
    // V2_NO_PRESENT_VSYNC=1 restores the free-running 15 ms presenter.
    {
        Uint32 rf = SDL_RENDERER_ACCELERATED | (dbg::is_one("V2_NO_PRESENT_VSYNC") ? 0 : SDL_RENDERER_PRESENTVSYNC);
        myRenderer_v2 = SDL_CreateRenderer(myWindow_v2, -1, rf);
        SDL_RendererInfo ri;
        v2_present_vsync = myRenderer_v2 && SDL_GetRendererInfo(myRenderer_v2, &ri) == 0 &&
                           (ri.flags & SDL_RENDERER_PRESENTVSYNC);
        v2_vsync_query_display(myWindow_v2);
        v2_log_out(Log::Present, "render_v2: presenter %s, display mode %.0f Hz (the game's vsync follows the display once the present interval is measured)\n",
               v2_present_vsync ? "vsync" : "15 ms sleep", g_display_hz);
    }
    // UX stage 9 step 3: no SDL logical size — v2_present_frame lays the
    // picture out itself (aspect / integer scale / filter / border options)
    // and creates the source texture with the sampling the FILTER asks for.
    myTexture_v2 = nullptr;
    myFormat_v2 = SDL_AllocFormat(SDL_PIXELFORMAT_RGBA8888);

#ifdef V2_ONLY
    // UX stage 8: game controllers (a failure only means no pads — the
    // headless/CI boxes have none). Already-plugged pads arrive as
    // SDL_CONTROLLERDEVICEADDED events on the first polls.
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
        v2_log_out(Log::Present, "render_v2: no game controller support (%s)\n", SDL_GetError());
#endif
    v2_log_out(Log::Present, "render_v2: Entering main loop...\n");
  }
}

// debug (2026-10-06): V2_UI_PAD_SCRIPT=<file> — a scripted game controller for the
// stands (there is no pad on the test boxes). A virtual SDL joystick is attached as
// a game controller (its mapping: button i = SDL_GameControllerButton i, axes 0..5 =
// SDL_GameControllerAxis 0..5), so it takes the real path: SDL_CONTROLLERDEVICEADDED
// → v2_coop_pad_added (player 1) → the events the real pad would produce. Script
// lines, applied when the game frame reaches F: `F btn B 1|0` (button B down/up),
// `F axis A V` (axis A to V, -32768..32767); '#' comments. V2_UI_TRACE=1 in v2_ui.cpp
// prints what the menu did with them.
#ifdef V2_ONLY
namespace {
struct PadScriptLine { int frame; int kind; int id; int value; };   // kind 0 = button, 1 = axis
std::vector<PadScriptLine> g_pad_script;
size_t g_pad_script_pos = 0;
SDL_Joystick* g_pad_virtual = nullptr;
int g_pad_script_state = -1;   // -1 unread, 0 none, 1 running
}
namespace {
void v2_pad_script_tick() {
    if (g_pad_script_state < 0) {
        g_pad_script_state = 0;
        const char* path = dbg::var("V2_UI_PAD_SCRIPT");
        if (!path || !*path) return;
        FILE* f = fopen(path, "r");
        if (!f) { v2_log(Log::Input, "V2-PAD-SCRIPT: cannot open %s\n", path); return; }
        char line[256];
        while (fgets(line, sizeof line, f)) {
            int fr, id, val; char kind[8];
            if (line[0] == '#' || sscanf(line, "%d %7s %d %d", &fr, kind, &id, &val) != 4) continue;
            g_pad_script.push_back({fr, strcmp(kind, "axis") == 0 ? 1 : 0, id, val});
        }
        fclose(f);
        const int idx = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX, SDL_CONTROLLER_BUTTON_MAX, 0);
        if (idx < 0) { v2_log(Log::Input, "V2-PAD-SCRIPT: no virtual joystick (%s)\n", SDL_GetError()); return; }
        char guid[64]; SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(idx), guid, sizeof guid);
        if (!SDL_IsGameController(idx)) {
            char map[512];
            snprintf(map, sizeof map, "%s,Virtual Pad,a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,rightstick:b8,"
                     "leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,dpleft:b13,dpright:b14,"
                     "leftx:a0,lefty:a1,rightx:a2,righty:a3,lefttrigger:a4,righttrigger:a5,", guid);
            if (SDL_GameControllerAddMapping(map) < 0) v2_log(Log::Input, "V2-PAD-SCRIPT: mapping rejected (%s)\n", SDL_GetError());
        }
        g_pad_virtual = SDL_JoystickOpen(idx);
        if (!g_pad_virtual) { v2_log(Log::Input, "V2-PAD-SCRIPT: cannot open the virtual joystick (%s)\n", SDL_GetError()); return; }
        g_pad_script_state = 1;
        v2_log(Log::Input, "V2-PAD-SCRIPT: %zu lines, virtual pad %s (game controller: %s)\n", g_pad_script.size(), guid, SDL_IsGameController(idx) ? "yes" : "NO");
    }
    if (g_pad_script_state != 1) return;
    // the script's clock: the game frame, kept advancing at the frame's pace (three presenter
    // iterations) while the game stands — an open menu pauses the game thread, and the script
    // must still reach the lines that close it
    static int last_frame = -1, stalled = 0;
    if (v2_frame_now() != last_frame) { last_frame = v2_frame_now(); stalled = 0; } else stalled++;
    const int clock = v2_frame_now() + stalled / 3;
    while (g_pad_script_pos < g_pad_script.size() && g_pad_script[g_pad_script_pos].frame <= clock) {
        const PadScriptLine& l = g_pad_script[g_pad_script_pos++];
        if (l.kind == 0) SDL_JoystickSetVirtualButton(g_pad_virtual, l.id, l.value ? SDL_PRESSED : SDL_RELEASED);
        else SDL_JoystickSetVirtualAxis(g_pad_virtual, l.id, (Sint16)l.value);
        v2_log(Log::Input, "V2-PAD-SCRIPT: f%d (clock %d) %s %d = %d\n", v2_frame_now(), clock, l.kind ? "axis" : "btn", l.id, l.value);
    }
}
}  // namespace
#else
namespace {
[[maybe_unused]] void v2_pad_script_tick() {}
}  // namespace
#endif

// one presenter iteration: the events, the pacing wait, the frame, the present
void v2_presenter_iteration(void)
{
    static int loop_counter = 0;
    void* _state = g_presenter_state;
    {
#ifdef V2_ONLY
      // the --max-frames fallback (formerly in v2_main.cpp's loop): the stop itself is taken
      // by the game thread at the frame boundary (v2_phase_post_flip3 / v2_blocking_loop_tick
      // → v2_only_clean_exit); this backs it up 120 frames later, for a game thread that
      // passes no frame boundary any more (a wait that never ends)
      if (g_v2only_max_frames > 0 && v2_frame_now() >= g_v2only_max_frames + 120 && !need_quit) {
          v2_log(Log::Present, "V2_ONLY: --max-frames=%d passed by 120 frames without a frame-boundary stop, exiting\n", g_v2only_max_frames);
          need_quit = true;
      }
      // V2_ONLY: orig window hidden, no event handler there → handle events here.
      // v2_input_poll_event = drop-in SDL_PollEvent wrapper for record/replay.
      v2_pad_script_tick();        // debug: V2_UI_PAD_SCRIPT (a scripted virtual game controller)
      SDL_Event event;
      while (v2_input_poll_event(&event) > 0) {
          // The touch overlay's fingers: handled here on the presenter's own thread, the same
          // thread that polls the keyboard and the controllers (Android only; a no-op elsewhere).
          if (event.type == SDL_FINGERDOWN || event.type == SDL_FINGERMOTION || event.type == SDL_FINGERUP) {
              v2_touch_handle_event(&event);
              continue;
          }
          // UX stage 3: F1 options menu (every mode) + --debug tools; a
          // consumed key never reaches the game input, and an open menu
          // drops the held game keys so nothing sticks under it (the pads'
          // held bits of every player too — 2026-10-06).
          if (v2_ui_handle_event(&event)) {
              if (v2_ui_menu_open.load()) { input_keys = 0; input_keys_v2 = 0; v2_coop_clear_held(); }
              continue;
          }
          switch (event.type) {
          case SDL_QUIT:
              need_quit = true;
              v2_net_shutdown();          // UX stage 8 step 3: tell the peers before the hard exit
              fflush(stdout);
              v2_midi_shutdown();   // UX stage 11: V2_MIDI_DUMP (_exit skips atexit)
              _exit(0);
              break;
          case SDL_KEYDOWN:
          case SDL_KEYUP:
              v2_presenter_key_event(event);
              break;
          // UX stage 8: game controllers — controller i is player i+1 (the first
          // one doubles the keyboard of player 1); buttons/sticks map to the
          // DOS action bits (v2_coop_pad_events). Player 1's bits take the
          // keyboard path above (tap accumulator + held words), the others go
          // to their player's accumulators. A recording keeps them as actions
          // (`ACTION@k` for the pads of players 2..3); in a lockstep game the
          // first pad is this client's player and goes through the batches.
          case SDL_CONTROLLERDEVICEADDED:   v2_coop_pad_added(event.cdevice.which); break;
          case SDL_CONTROLLERDEVICEREMOVED: v2_coop_pad_removed(event.cdevice.which); break;
          case SDL_CONTROLLERBUTTONDOWN:
          case SDL_CONTROLLERBUTTONUP:
          case SDL_CONTROLLERAXISMOTION: {
              // 2026-10-06: the options menu on a controller (v2_ui_handle_pad: R3 toggles it;
              // open: d-pad / stick, A, B). The pads' state machine runs regardless, so the
              // held state is coherent when the menu closes; while it is open nothing of the
              // pads reaches the game, and the held game bits of every player are dropped
              // the way the keyboard's are (an opened menu must leave nothing stuck under it).
              const bool menu_took = v2_ui_handle_pad(&event);
              V2CoopPadEv ev[4]; int n = v2_coop_pad_events(&event, ev, 4);
              { static const bool tr = dbg::is_set("V2_UI_TRACE");   // debug: every controller event and what became of it
                if (tr) v2_log(Log::Input, "V2-PAD-EV f%d t=%u %s %d=%d -> menu_took=%d open=%d bits=%d\n", v2_frame_now(), SDL_GetTicks(),
                                event.type == SDL_CONTROLLERAXISMOTION ? "axis" : event.type == SDL_CONTROLLERBUTTONDOWN ? "down" : "up",
                                event.type == SDL_CONTROLLERAXISMOTION ? event.caxis.axis : event.cbutton.button,
                                event.type == SDL_CONTROLLERAXISMOTION ? event.caxis.value : 1, menu_took ? 1 : 0, v2_ui_menu_open.load() ? 1 : 0, n); }
              if (menu_took || v2_ui_menu_open.load()) {
                  if (v2_ui_menu_open.load()) { input_keys = 0; input_keys_v2 = 0; v2_coop_clear_held(); }
                  break;
              }
              for (int i = 0; i < n; i++) {
                  if (ev[i].player == 0) {   // player 1's pad: the keyboard's bits (record, lockstep, tap edge)
                      v2_presenter_apply_action(ev[i].bits, ev[i].down);
                      continue;
                  }
                  v2_input_record_bits(ev[i].player, ev[i].bits, ev[i].down ? 1 : 0);
                  if (v2_net_active()) continue;
                  v2_coop_key(ev[i].player, ev[i].bits, ev[i].down, false);
              }
              break;
          }
          }
      }
#endif
      // НЕ вызываем SDL_PollEvent (test mode) - события обрабатываются только в первом окне
      // Это избегает конфликтов с обработкой событий
#ifdef V2_ONLY
      v2_touch_tick();             // the menu opened/closed elsewhere: drop the fingers' held inputs
      v2_ui_pad_tick();            // the menu: a controller direction held repeats
#endif

      if ((loop_counter & 127) == 0) v2_vsync_query_display(myWindow_v2);   // the window may have moved to another display
      v2_pacing_apply(myRenderer_v2);   // PACING < VSYNC | VRR >
      if (v2_pacing_vrr()) v2_presenter_wait_flip(20);   // VRR: one present per game flip, the display follows the game
      else v2_vsync_latch_sleep();      // with the vsync lock: snapshot just before the refresh, after the game's flip for it
      render_callback_v2(_state);  // snapshot drawBuffer→stableBuffer + sprite replay
      // STATS: sub-frame delivery — how many of the game's distinct flips this present skipped
      // (drops) or repeated (doubles, counted only when the game is flipping and nothing is
      // interpolated: one present per sub-frame is the contract of the 60 Hz lock)
      { static uint32_t seen = 0; static bool init = false;
        const uint32_t seq = v2_smooth_subframe_seq();
        if (init) {
            const uint32_t d = seq - seen;
            const double since_flip_ms = (double)(SDL_GetPerformanceCounter() - v2_smooth_last_flip_ticks()) / (double)SDL_GetPerformanceFrequency() * 1000.0;
            const bool flowing = since_flip_ms < 3.0 * 16.7;
            if (d >= 2) v2_stats.flip_drops.fetch_add(d - 1, std::memory_order_relaxed);
            if (d == 0 && flowing && g_vs_locked.load(std::memory_order_relaxed) && !v2_smooth_effective() && !v2_pacing_vrr())
                v2_stats.flip_doubles.fetch_add(1, std::memory_order_relaxed);
        }
        seen = seq; init = true; }
#ifndef HEADLESS
      updateDraw_v2();             // читает только stableBuffer
#else
      // Headless dummy video — pure presenter blit skipped (the
      // stableBuffer snapshot above still runs: it feeds the A2 extraction).
#endif
      // Frame counter in the window title (updated every ~10 frames) — handy
      // when recording replays: the number matches the .inp frame column.
      {
          // the engine's game_frame: engine/engine.h
          static int last_shown = -1;
          int f = v2_frame_now();
          if (f - last_shown >= 10 || f < last_shown) {
              last_shown = f;
              char t[64];
              snprintf(t, sizeof(t), "Lost Vikings v2 - frame %d", f);
              if (myWindow_v2) SDL_SetWindowTitle(myWindow_v2, t);
          }
      }
      if (!v2_pacing_vrr()) v2_present_sleep();   // stage 6.3: single pacing source (v2_timing.h); VRR paces on the flips

      loop_counter++;
    }
}

void v2_presenter_loop(void)
{
  while (!need_quit) {
#ifdef V2_ONLY
    // Android app pause: stop presenting and forget held touches; the game thread parks on its own gate.
    if (v2_app_pause_requested()) touch_clear_all_state();
    v2_app_pause_gate(false, false);
    if (need_quit) break;
#endif
    if (myWindow_v2) v2_presenter_iteration();
    else SDL_Delay(50);   // no window (its creation failed): the game runs on, this only waits for the quit
  }
}

// the test build's render thread: the presenter beside the two game threads
void render_thread_proc_v2(void* _state)
{
  v2_presenter_init(_state);
  v2_presenter_loop();
}

void render_init_v2(void* state)
{
  // Allocate myDrawInfo_v2 synchronously on the game thread BEFORE spawning the
  // detached v2 render thread — it gates the entire v2 mirror and is written via
  // drawPixel from frame 0. Async calloc in the thread raced startup under heavy
  // parallel load → NULL deref @ f0 / nondeterministic v2 activation.
  if (!myDrawInfo_v2) {
    myDrawInfo_v2 = (myDrawInfoS_v2 *)calloc(1, sizeof(myDrawInfoS_v2));
    assert(myDrawInfo_v2);
  }
#ifdef V2_ONLY
  // the game build (2026-09-15): the presenter lives on the main thread — the window and the
  // renderer are created here, on the caller's (main) thread; v2_main.cpp runs the loop
  v2_presenter_init(state);
#else
  render_thread_v2 = std::thread(render_thread_proc_v2, state);
  render_thread_v2.detach();
#endif
}
