// The engine (src/sdl/engine/engine.h): what a running game keeps beside its DS is one object, a state knows the
// engine it belongs to, and a second engine beside the game's has segments, words, a frame, pages and a shadow VGA
// of its own.
#include <cstdint>
#include <cstring>
#include <memory>
#include "unit.h"
#include "engine/engine.h"
#include "engine/memory.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_render_funcs.h"

namespace {
// A world of the test's own: a state that is its own fields, with an engine and that engine's segments — none of
// them the game's.
struct World {
    V2EngineParts parts;                                   // every part new, as an engine's start
    V2FarMemory* const mem = parts.mem;
    std::unique_ptr<V2GsEvac> fields{new V2GsEvac()};
    Engine eng{*parts.mem, *parts.frame, *parts.pages, *parts.video, *parts.sound};
    GameState g{*fields, eng};
    World() {
        // the segment words as the game build numbers them (v2_alloc_segments_12ab8), without the loads behind them
        g.seg_tilegfx(0x1000); g.seg_gs(0x18B8); g.seg_tiledata(0x1AB8); g.seg_tilemap(0x1E18);
        g.seg_fs(0x212B); g.seg_sprite(0x2D33);
    }
};
}

UNIT_TEST(engine_a_state_made_without_an_engine_names_the_games) {
    static uint8_t img[V2_DS_IMAGE_SIZE];
    GameState of_an_image{img};
    CHECK(&of_an_image.eng == &g_engine);
    static V2GsEvac fields;
    GameState of_its_fields{fields};
    CHECK(&of_its_fields.eng == &g_engine);
    CHECK(&g_game.eng == &g_engine);
}

UNIT_TEST(engine_a_new_engine_starts_with_the_values_the_games_has) {
    World w;
    CHECK(&w.g.eng == &w.eng);
    CHECK(&w.eng.mem == w.mem);
    CHECK_EQ(w.eng.current_level, 0xFFFF);             // no level loaded yet
    CHECK_EQ(w.eng.world_gen, 0u);
    CHECK(w.eng.archive == nullptr);
    CHECK(!w.eng.world_loaded);
    CHECK(!w.eng.startup_done);
    CHECK_EQ(w.eng.vm_di_track, 0);
    CHECK_EQ(w.mem->sprite_loaded_end, 0u);
    CHECK(!w.mem->fs_valid);
}

UNIT_TEST(engine_a_segment_of_a_state_is_its_engines_buffer) {
    World w;
    CHECK(v2_resolve_segment(0x212B, w.g) == w.mem->fs);
    CHECK(v2_resolve_segment(0x1E18, w.g) == w.mem->tilemap);
    CHECK(v2_resolve_segment(0x1000, w.g) == w.mem->tilegfx);
    CHECK(v2_resolve_segment(0x2D33, w.g) == w.mem->sprite);
    CHECK(v2_resolve_segment(0x2D34, w.g) == w.mem->sprite + 16);   // a paragraph inside the sprite block
    CHECK(v2_resolve_segment(0x212B, w.g) != g_engine.mem.fs);      // not the game's
}

UNIT_TEST(engine_far_memory_of_a_state_is_its_engines) {
    World w;
    const uint8_t games = g_engine.mem.fs[0x1234];     // the game's byte stays what it is
    w.mem->fs[0x1234] = (uint8_t)(games ^ 0x5A);
    CHECK_EQ(v2_far_get(0x212B, 0x1234, w.g), (uint8_t)(games ^ 0x5A));
    CHECK_EQ(g_engine.mem.fs[0x1234], games);
    // a store through a cursor lands in this engine's buffer, and a read behind it sees it
    V2FarCursor to(0x1E18, 0x0010, true, w.g);
    to.put(0x11); to.put(0x22);
    CHECK_EQ(w.mem->tilemap[0x10], 0x11);
    CHECK_EQ(w.mem->tilemap[0x11], 0x22);
    CHECK_EQ(v2_far_get16(0x1E18, 0x0010, w.g), 0x2211);
    // past the tile map block's end (313h paragraphs) stands the control block of the next allocation — the FS
    // block, C08h paragraphs — and behind it that block's own bytes: this engine's
    CHECK_EQ(v2_far_get(0x1E18, 0x3130, w.g), 0x4D);
    CHECK_EQ(v2_far_get16(0x1E18, 0x3133, w.g), 0x0C08);
    w.mem->fs[0] = 0x77;
    CHECK_EQ(v2_far_get(0x1E18, 0x3140, w.g), 0x77);
}

UNIT_TEST(engine_a_load_makes_its_own_engines_block_longer) {
    World w;
    const uint32_t games = g_engine.mem.tilemap_loaded_end;
    v2_far_loading(0x1E18, 0x3000, 0x400, w.g);        // a map that ends behind the block's 3130h bytes
    CHECK_EQ(w.mem->tilemap_loaded_end, 0x3400u);
    CHECK_EQ(g_engine.mem.tilemap_loaded_end, games);
    w.mem->tilemap[0x3200] = 0x99;                     // the block is that long now: its own byte, not the neighbour's
    CHECK_EQ(v2_far_get(0x1E18, 0x3200, w.g), 0x99);
}

UNIT_TEST(engine_the_game_builds_segments_are_numbered_per_engine) {
    World a, b;
    CHECK_EQ(v2_alloc_recorded_10d9f(a.g, 0x8B8), 0x1000);
    CHECK_EQ(v2_alloc_recorded_10d9f(a.g, 0x200), 0x18B8);
    CHECK_EQ(v2_alloc_recorded_10d9f(b.g, 0x8B8), 0x1000);   // another engine starts its own count
    CHECK_EQ(a.mem->synth_paragraphs, 0x8B8 + 0x200);
    CHECK_EQ(b.mem->synth_paragraphs, 0x8B8);
}

UNIT_TEST(engine_a_new_engines_frame_pages_and_video_start_empty) {
    World w;
    CHECK(&w.eng.frame == w.parts.frame);
    CHECK(&w.eng.pages == w.parts.pages);
    CHECK(&w.eng.video == w.parts.video);
    const V2Frame& f = *w.parts.frame;
    CHECK(!f.chunk_bg_valid); CHECK(!f.last_frame_tiles); CHECK(!f.vm_in_frame); CHECK(!f.compose_at_flip);
    CHECK_EQ(f.render_buf[sizeof f.render_buf - 1], 0);
    const V2Pages& p = *w.parts.pages;
    CHECK_EQ(p.epoch, 1u);                             // the first erase epoch: a cell's 0 is older than any command
    CHECK(!p.tile_init); CHECK(!p.late_valid); CHECK_EQ(p.late_n, 0);
    CHECK_EQ(p.frame_draws.n, 0); CHECK_EQ(p.frame_strip.n, 0);
    for (int i = 0; i < 3; i++) { CHECK_EQ(p.list[i].n, 0); CHECK_EQ(p.baked_n[i], 0); CHECK_EQ(p.baked_bytes[i], 0u); }
    CHECK(p.tile_override == nullptr);
    CHECK_EQ(p.cell_epoch[2][32767], 0u);
    const V2Video& v = *w.parts.video;
    CHECK_EQ(v.crtc, 0u); CHECK_EQ(v.pan, 0); CHECK(!v.bg_writer);
    CHECK_EQ(v.vga[65536 * 4 - 1], 0); CHECK_EQ(v.cov[65536 * 4 - 1], 0); CHECK_EQ(v.dac[767], 0);
}

UNIT_TEST(engine_a_pass_paints_the_engine_of_the_state_its_thread_renders) {
    World w;
    const uint32_t at = 0x1234u * 4u;                   // the shadow VGA's bytes of address 1234h, plane 0 first
    const uint8_t games_vga = g_engine.video.vga[at + 2], games_bg = g_engine.video.bg[at + 2];
    const uint8_t games_px = g_engine.video.vga[0x2000u * 4u + 1];
    const int games_late_n = g_engine.pages.late_n;
    const bool games_tile_init = g_engine.pages.tile_init;
    const uint8_t val = (uint8_t)(games_vga ^ 0xA5);
    v2_tls_state = &w.g;                                // this thread's passes render w's state
    v2_vga_fill_span(0x1234, 3, val);                   // three addresses of the VGA, their four planes
    v2_vga_glyph_px(0x2000, 1, (uint8_t)(games_px ^ 0x5C));   // one address, one plane
    v2_late_list_begin(); v2_late_list_add(0x26); v2_late_list_add(0x4C);
    v2_page_tile_set(0x34, 0x0102, 0xBEEF);             // the tile word of a cell of the page of role 34h
    v2_tls_state = nullptr;
    const V2Video& v = *w.parts.video;
    for (uint32_t i = 0; i < 12; i++) { CHECK_EQ(v.vga[at + i], val); CHECK_EQ(v.cov[at + i], 1); CHECK_EQ(v.bg[at + i], val); }
    CHECK_EQ(v.cov[at + 12], 0);                        // the fill ends there
    CHECK_EQ(v.vga[0x2000u * 4u + 1], (uint8_t)(games_px ^ 0x5C));
    CHECK_EQ(v.cov[0x2000u * 4u + 1], 1);
    CHECK_EQ(v.cov[0x2000u * 4u + 0], 0);               // the plane beside it is not written
    CHECK_EQ(g_engine.video.vga[at + 2], games_vga);    // the game's shadow VGA is what it was
    CHECK_EQ(g_engine.video.bg[at + 2], games_bg);
    CHECK_EQ(g_engine.video.vga[0x2000u * 4u + 1], games_px);
    const V2Pages& p = *w.parts.pages;
    CHECK(p.late_valid); CHECK_EQ(p.late_n, 2); CHECK_EQ(p.late_slots[0], 0x26); CHECK_EQ(p.late_slots[1], 0x4C);
    CHECK_EQ(g_engine.pages.late_n, games_late_n);
    CHECK(p.tile_init);
    CHECK_EQ(p.tile[1][0x0102 >> 1], 0xBEEF);           // role 34h is the second page
    CHECK_EQ(p.tile[0][0x0102 >> 1], 0xFFFF);           // the other pages' cell: never painted — the map's word
    CHECK_EQ(p.tile[2][0x0102 >> 1], 0xFFFF);
    CHECK(g_engine.pages.tile_init == games_tile_init);
}
