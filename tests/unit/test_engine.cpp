// The engine (src/sdl/engine/engine.h): what a running game keeps beside its DS is one object, a state knows the
// engine it belongs to, and a second engine beside the game's has segments and words of its own.
#include <cstdint>
#include <cstring>
#include <memory>
#include "unit.h"
#include "engine/engine.h"
#include "engine/memory.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"

namespace {
// A world of the test's own: a state that is its own fields, with an engine and that engine's segments — none of
// them the game's.
struct World {
    std::unique_ptr<V2FarMemory> mem{new V2FarMemory()};   // zero, as an engine's segments start
    std::unique_ptr<V2GsEvac> fields{new V2GsEvac()};
    Engine eng{*mem};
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
    CHECK(&w.eng.mem == w.mem.get());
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
