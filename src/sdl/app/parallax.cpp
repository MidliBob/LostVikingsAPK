// parallax.cpp — the parallax layer of the console levels: load and tick.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "app/log.h"
#include "app/parallax.h"
#include "engine/engine.h"
#include "debug/vars.h"
#include "engine/resources.h"
#include "engine/sound.h"
#include "engine/words.h"
#include "v2_assets.h"
#include "v2_gamestate.h"
#include "v2_ui.h"

// ============================================================================
// UX stage 2: SNES parallax layer — load / tick (app/parallax.h V2ParallaxLayer).
// The chunks are read through the open-asset store WITHOUT the archive
// loader's DS side effects (no header mirror at 2BB4, no FS ring): the layer
// is display-lane state, the DS of a mod level must stay what the canon
// engine would hold.
// ============================================================================
// (The layer of the level the game runs is the engine's parallax, and the block it points into the engine's
// parallax_block: engine/engine.h.)
namespace {
// one level's layer as its two chunks decompress: written by the load that makes it, by nobody after it is published
struct ParBlock {
    alignas(uint16_t) uint8_t mapbuf[4 + 128 * 128 * 2];   // (the cells are read as words from +4)
    uint8_t tilebuf[2 + 1024 * 64];
};
}  // namespace
std::shared_ptr<const void> v2_parallax_hold(const GameState& g) { return g.eng.parallax_block; }

bool v2_parallax_read_private(uint16_t cid, uint8_t* dest, uint32_t max_size, uint32_t* out_len) {
    static uint8_t rec[0x10000 + 16];
    uint8_t hdr8[8]; uint16_t dsize = 0;
    uint32_t clen = v2_assets_read(cid, hdr8, &dsize, rec, sizeof(rec));
    // the lead u16 of a comp block is size-1 (the archive canon: the LZSS
    // loop runs until the count underflows, i.e. size+1 iterations)
    if (clen < 2 || (uint32_t)dsize + 1 > max_size) return false;
    *out_len = v2_lzss_decompress(rec + 2, clen - 2, dest, max_size, dsize);
    return *out_len == (uint32_t)dsize + 1;
}

void v2_parallax_load(GameState& g) {
    g.eng.parallax.on = false;
    static const bool off = dbg::is_zero("V2_PARALLAX");
    if (off) return;
    v2_options_ensure_loaded();
    if (!v2_options.parallax.load()) return;      // UX stage 3: the options menu switch
    uint16_t mc = g.word(0x25EC);           // head +0x39
    uint16_t tc = g.word(0x25EE);           // head +0x3B
    if (mc == 0xFFFF || tc == 0xFFFF || mc == 0 || tc == 0) return;
    if (!v2_assets_on()) return;
    uint32_t ml = 0, tl = 0;
    // a new block for this level: the one before stays as it is for the flips that still show it
    std::shared_ptr<ParBlock> blk = std::make_shared<ParBlock>();
    uint8_t* const mapbuf = blk->mapbuf; uint8_t* const tilebuf = blk->tilebuf;
    if (!v2_parallax_read_private(mc, mapbuf, sizeof(blk->mapbuf), &ml) ||
        !v2_parallax_read_private(tc, tilebuf, sizeof(blk->tilebuf), &tl)) {
        v2_log(Log::Content, "V2-PARALLAX: level %d: chunks %04X/%04X unreadable\n", g.level(), mc, tc);
        return;
    }
    uint16_t w = mapbuf[0] | (mapbuf[1] << 8);
    uint16_t h = mapbuf[2] | (mapbuf[3] << 8);
    uint32_t n = tilebuf[0] | (tilebuf[1] << 8);
    if (!w || !h || 4u + (uint32_t)w * h * 2u > ml || 2u + n * 64u > tl) {
        v2_log(Log::Content, "V2-PARALLAX: level %d: bad chunk geometry w=%u h=%u n=%u (%u/%u B)\n",
                g.level(), w, h, n, ml, tl);
        return;
    }
    g.eng.parallax.w = w; g.eng.parallax.h = h; g.eng.parallax.ntiles = n;
    g.eng.parallax.fx = g.word(0x25F2);        // head +0x3F
    g.eng.parallax.fy = g.word(0x25F4);        // head +0x41
    g.eng.parallax.acc_x = g.eng.parallax.acc_y = 0;
    // optional trailer after the cells: [off_x u16][off_y u16] phase offsets in px
    // (smd2pc.genesis_plane_b_pair — the Starship scene's starfield starts where the
    // console's plane stands at the scene's first frame; stage-2 SNES pairs have none)
    g.eng.parallax.off_x = g.eng.parallax.off_y = 0;
    {
        const uint32_t cells_end = 4u + (uint32_t)w * h * 2u;
        if (ml >= cells_end + 4u) {
            g.eng.parallax.off_x = mapbuf[cells_end] | (mapbuf[cells_end + 1] << 8);
            g.eng.parallax.off_y = mapbuf[cells_end + 2] | (mapbuf[cells_end + 3] << 8);
        }
    }
    g.eng.parallax.tiles = tilebuf + 2;
    g.eng.parallax.map = (const uint16_t*)(mapbuf + 4);
    g.eng.parallax_block = blk;                // published: nothing writes the block from here on
    g.eng.parallax.on = true;
    v2_log(Log::Content, "V2-PARALLAX: level %d: map %04X %ux%u tiles, tileset %04X %u tiles, fx=%04X fy=%04X off=(%u,%u)\n",
            g.level(), mc, w, h, tc, n, g.eng.parallax.fx, g.eng.parallax.fy,
            g.eng.parallax.off_x, g.eng.parallax.off_y);
}

// One game tick: the autoscroll axes advance by f/256 px per CONSOLE frame
// (60 Hz) — at the 70 Hz tick that is f*6/7 in 1/256 px, kept exact in an
// accumulator of 1/1792 px, wrapped at the map period.
void v2_parallax_tick(GameState& g) {
    V2ParallaxLayer& par = g.eng.parallax;
    if (!par.on) return;
    if (par.fx & 0x8000) {
        uint32_t period = (uint32_t)par.w * 8u * 1792u;
        par.acc_x = (par.acc_x + (uint32_t)(par.fx & 0x7FFF) * 6u) % period;
    }
    if (par.fy & 0x8000) {
        uint32_t period = (uint32_t)par.h * 8u * 1792u;
        par.acc_y = (par.acc_y + (uint32_t)(par.fy & 0x7FFF) * 6u) % period;
    }
}
