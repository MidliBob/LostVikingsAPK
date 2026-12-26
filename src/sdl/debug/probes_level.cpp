// probes_level.cpp — the forensics of the password screen and of the level progression, taken out of the functions
// they stood in: V2_PW_TRACE (the four password characters and the selector word frame by frame; the characters
// op D3 verifies) and V2_NEXTLVL_TRACE (every VM store into DS_LEVEL_LOAD). Closed investigations' instruments:
// env-gated, silent otherwise.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "debug/probes.h"
#include "app/log.h"
#include "debug/vars.h"
#include "engine/engine.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/words.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"

// The frame's begin once the frame is counted.
void v2_probe_pw_frame(void) {
    // V2_PW_TRACE=1: password-screen input forensics (level2 replay saga) —
    // log every change of the 4 password char words (ds:0x310..0x316) and the
    // N/P/Q selector word_28923 (ds:0x443) with the frame it landed on.
    {
        static const bool pw_trace = dbg::is_one("V2_PW_TRACE");
        if (pw_trace) {
            static uint16_t prev[5] = {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF};
            const GameState& g = g_game;
            uint16_t cur[5] = {
                g.pw_chars(0), g.pw_chars(1),
                g.pw_chars(2), g.pw_chars(3),
                g.quit_active(),
            };
            for (int i = 0; i < 5; i++) if (cur[i] != prev[i]) {
                v2_log(Log::Probe, "V2-PW: f%d %s[%d] %04X->%04X ('%c')\n",
                    g.eng.game_frame, i < 4 ? "char" : "sel", i < 4 ? i : 0,
                    prev[i], cur[i],
                    (cur[i] & 0x7F) >= 0x20 ? (char)(cur[i] & 0x7F) : '?');
                prev[i] = cur[i];
            }
        }
    }
}

// Op D3 (sub_12829, the password verify) has read the four characters.
void v2_probe_pw_verify(uint16_t pw0, uint16_t pw1, uint16_t pw2, uint16_t pw3) {
    if (dbg::is_set("V2_PW_TRACE"))
        v2_log(Log::Probe, "V2-PW: f%d op_D3 verify '%c%c%c%c'\n", g_engine.game_frame,
            (char)(pw0 & 0x7F), (char)(pw1 & 0x7F), (char)(pw2 & 0x7F), (char)(pw3 & 0x7F));
}

// V2_NEXTLVL_TRACE=1 (progression): log every VM write into
// DS_LEVEL_LOAD with the executing object + bytecode pc — the
// "who sets the next level" forensics channel. The VM's write path reports its stores while this is armed
// (engine/watch.h, v2_watch_ds_write).
bool v2_probe_nextlvl_armed(void) {
    return dbg::is_one("V2_NEXTLVL_TRACE");
}
void v2_probe_nextlvl_write(uint16_t obj, uint16_t pc, uint16_t addr, uint16_t val, const GameState& g) {
    if (addr == DS_LEVEL_LOAD) {
        // the engine's game_frame: engine/engine.h
        v2_log(Log::Probe, "V2-NEXTLVL: f%d obj=%02X pc=%04X val=%04X (level=%04X)\n",
                g.eng.game_frame, obj, pc,
                val, g.word(DS_LEVEL));
    }
}

// sub_12ab8 (the segments' allocation and the first chunks): chunk 2 — the password table — is decompressed.
void v2_probe_pwd_table(GameState& g) {
    // V2_PWD_DUMP=1: dump the password table (37 levels × 4 bytes at
    // ds:0x85A5..0x8639; orig sub_12829 reads them with mask 0x7F → ASCII).
    // Handy when planning record.sh scenarios that need level passwords.
    if (dbg::is_set("V2_PWD_DUMP")) {
        v2_log(Log::Probe, "V2-PWD-TABLE:\n");
        for (int lvl = 0; lvl < 37; lvl++) {
            uint16_t off = 0x85A5 + lvl * 4;
            char pw[5] = {0};
            for (int i = 0; i < 4; i++) pw[i] = g.byte((uint16_t)(off + i)) & 0x7F;
            v2_log(Log::Probe, "  level %2d (0x%02X): '%c%c%c%c'  raw=%02X %02X %02X %02X\n",
                lvl, lvl, pw[0], pw[1], pw[2], pw[3],
                g.byte(off), g.byte((uint16_t)(off+1)), g.byte((uint16_t)(off+2)), g.byte((uint16_t)(off+3)));
        }
    }
}
