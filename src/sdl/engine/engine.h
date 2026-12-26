// engine.h — the engine: what a running game is beside its DS.
//
// The game's state is two things. Its DS — the original's data segment, the fields of v2_gamestate.h — is what the
// original's code reads and stores, and what a function of the engine takes as `GameState& g`. Everything else the
// port keeps for a running game is the engine below: the level's segments (the original's other allocations), and
// what the port's own code remembers from one call to the next. A state knows its engine — g.eng — so a function
// reaches the two through the one handle it is given. (Not here yet, and still variables of their files: the sound
// driver's world, the frame counters, the input words, the view's size.)
//
// The big parts are objects of their own that an engine names — the level's segments, the frame the game thread
// composes, the pages' lists, the shadow VGA: the game's own stand in engine/engine.cpp, a second engine brings
// its own. The words are the engine's members, each with the value it starts with.
#pragma once
#include <cstdint>
#include <cstdio>
#include "engine/memory.h"   // V2FarMemory
struct V2Frame;   // v2_render_funcs.h: the frame the game thread composes — the render buffer, the HUD band
struct V2Pages;   // v2_render_funcs.h: the pages' lists, their tile words and erase epochs, the frame's lists
struct V2Video;   // v2_render_funcs.h: the shadow VGA and its DAC

struct Engine {
    V2FarMemory& mem;   // the level's segments (engine/memory.h)
    V2Frame& frame;     // what the passes paint for the game thread (v2_render_funcs.h)
    V2Pages& pages;     // what the three VGA pages hold (v2_render_funcs.h)
    V2Video& video;     // the shadow VGA and its DAC (v2_render_funcs.h)

    // --- the loader (engine/resources.cpp) ---
    FILE* archive = nullptr;              // v2's own DATA.DAT handle: the original's is the DOS handle at ds:2BB2h
    // --- the level (engine/level.cpp, engine/loop.cpp) ---
    bool world_loaded = false;            // the first level has been loaded (the startup, a state image): there is a world to show, to save, to list
    uint16_t current_level = 0xFFFF;      // the level the loader loaded last (v2_load_level_11080 skips a level that is loaded)
    // The world generation: bumped on the game thread wherever the world is rebuilt wholesale — a level load
    // (sub_11080 mirror, after the fade-out of the old world; a transition, a death restart of the same level
    // number, the password / debug / START_LEVEL jumps all pass there), a state image (debug LOAD, the lockstep's
    // images), a rewind step. The presenter's history across flips (the camera's frame ring, the presentation
    // camera, the object motion history, the sub-frame pairing) holds within one generation only: the camera and
    // the objects of a new world did not travel from where the old world left them. (engine/loop.h says more.)
    uint32_t world_gen = 0;
    // UX stage 9: the console-finale variant head is loaded (v2_load_template);
    // op 13/D9 then keeps palette row 192 for the crowd like the SNES does
    bool console_variant = false;
    // The transpiled gen-code bakes template bytecode constants
    // into C. A modded template chunk (e.g. the SMD-scene ladder patch in 1C6)
    // would silently execute canon constants — detect it when the template is
    // (re)loaded and route that world through the classic interpreter instead.
    // Canon FNV-1a over the six template chunks' decompressed payloads
    // (assets == DATA.DAT stream, round-trip-judged in stage 5).
    bool gen_tmpl_dirty = false;
    // --- the script VM (engine/vm_core.cpp) ---
    // Carries the shadow DI across objects within a VM pass: the
    // dispatcher itself never writes di, so each object's entry di is the
    // previous object's exit di / the priority-loop counter at sub_14207.
    uint16_t vm_di_track = 0;
    uint16_t pre_vm_transition = 0;       // ds:0x32F before pre-VM phase modifies it (test mode's watch reads it)
    int tile_dirty_calls = 0;             // the calls of sub_13fc2's mirror so far (the verification prints it)
    // --- the palette (engine/palette.cpp) ---
    uint8_t pal_tick_acc = 0;             // the console palette-tick accumulator (LVX_PALTICK3; v2_pal_ui_cycle_101be has the model). Reset on level load.
    // --- the frame loop (engine/loop.cpp, engine/video.cpp) ---
    bool frame_active = false;            // true between frame_begin and frame_end, false when JMP sub_11080 skips rest
    bool in_115d2_transition_render = false;   // transition-path flag (see note at v2_game_loop_post_vm)
    // Set true ONLY while inside v2_phase_post_vm (NOT when game_loop_post_vm is called
    // from sub_11080 transition path — a level's load, the game's entry included). Used to gate
    // check_hash so it doesn't compare against stale snapshot during level init.
    bool in_phase_post_vm = false;
    // Tracks whether v2_pw_pre_loop entered orig's loc_103b7/loc_10469 path and
    // called v2_save_game_1450b (sets shadow[0x342/343/344]=8). When true, v2_pw_post_loop
    // must mirror orig's JMP sub_14590 cleanup at end-of-flow (clears those bytes
    // + re-runs palette transform).
    bool pw_did_save_1450b = false;
    // Per-iter exit reason captured by v2_pw_iter_body — read by v2_pw_post_loop
    // to decide whether to set word_28814 |= 2 (Y / quit-to-DOS confirmation).
    uint16_t pw_last_exit_ax = 0;
    bool pw_last_exit_valid = false;
    int render_frame = 0;                 // the deterministic render-frame index: one per game frame, not inflated by the blocking loops
    int pageflip_count = 0;               // the page flips so far (sub_16775's mirror)
    // The page lists (v2_render_funcs.h): what the type handler just painted — nothing (a window gate
    // returned), or the sprite with this column mask and these top/bottom strip clips. Filled
    // by the three handlers, read by the sub_1DD9C mirror right after the dispatch.
    struct DrawClip { uint8_t drawn, mand, clip_top, clip_bot; } draw_clip = {};
    // --- the startup (engine/startup.cpp) ---
    bool startup_done = false;            // v2_startup has run: the one-time initialization of the original's 0000h..0014h call chain

    constexpr Engine(V2FarMemory& memory, V2Frame& frame_, V2Pages& pages_, V2Video& video_)
        : mem(memory), frame(frame_), pages(pages_), video(video_) {}
};
// (The game's own engine, g_engine, is declared beside GameState in v2_gamestate.h — it is the engine of a state
// made without one — and defined in engine/engine.cpp.)

// An engine with parts of its own, for what makes one beside the game's: the parts first, then the engine that
// names them.
struct V2EngineParts {
    V2FarMemory* mem; V2Frame* frame; V2Pages* pages; V2Video* video;
    V2EngineParts();    // every part new and in its starting state (engine/engine.cpp)
    ~V2EngineParts();
    V2EngineParts(const V2EngineParts&) = delete;
    V2EngineParts& operator=(const V2EngineParts&) = delete;
};
