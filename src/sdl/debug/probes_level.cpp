// probes_level.cpp — the forensics of the password screen and of the level progression, taken out of the functions
// they stood in: V2_PW_TRACE (the four password characters and the selector word frame by frame; the characters
// op D3 verifies) and V2_NEXTLVL_TRACE (every VM store into DS_LEVEL_LOAD). Closed investigations' instruments:
// env-gated, silent otherwise.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "debug/probes.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"

// The frame's begin once the frame is counted.
void v2_probe_pw_frame(void) {
    // V2_PW_TRACE=1: password-screen input forensics (level2 replay saga) —
    // log every change of the 4 password char words (ds:0x310..0x316) and the
    // N/P/Q selector word_28923 (ds:0x443) with the frame it landed on.
    {
        static int pw_trace = -1;
        if (pw_trace < 0) { const char* e = getenv("V2_PW_TRACE"); pw_trace = (e && e[0]=='1') ? 1 : 0; }
        if (pw_trace) {
            static uint16_t prev[5] = {0xFFFF,0xFFFF,0xFFFF,0xFFFF,0xFFFF};
            uint8_t* s_ = v2_vm_shadow_ds;
            uint16_t cur[5] = {
                v2gs(s_).pw_chars(0), v2gs(s_).pw_chars(1),
                v2gs(s_).pw_chars(2), v2gs(s_).pw_chars(3),
                v2gs(s_).quit_active(),
            };
            for (int i = 0; i < 5; i++) if (cur[i] != prev[i]) {
                fprintf(stderr, "V2-PW: f%d %s[%d] %04X->%04X ('%c')\n",
                    v2_dbg_pre_vm_iter, i < 4 ? "char" : "sel", i < 4 ? i : 0,
                    prev[i], cur[i],
                    (cur[i] & 0x7F) >= 0x20 ? (char)(cur[i] & 0x7F) : '?');
                prev[i] = cur[i];
            }
        }
    }
}

// Op D3 (sub_12829, the password verify) has read the four characters.
void v2_probe_pw_verify(uint16_t pw0, uint16_t pw1, uint16_t pw2, uint16_t pw3) {
    if (getenv("V2_PW_TRACE"))
        fprintf(stderr, "V2-PW: f%d op_D3 verify '%c%c%c%c'\n", v2_dbg_pre_vm_iter,
            (char)(pw0 & 0x7F), (char)(pw1 & 0x7F), (char)(pw2 & 0x7F), (char)(pw3 & 0x7F));
}

// V2_NEXTLVL_TRACE=1 (#104 progression): log every VM write into
// DS_LEVEL_LOAD with the executing object + bytecode pc — the
// "who sets the next level" forensics channel. The VM's write path reports its stores while this is armed
// (engine/watch.h, v2_watch_ds_write).
bool v2_probe_nextlvl_armed(void) {
    const char* e = getenv("V2_NEXTLVL_TRACE");
    return e && e[0]=='1';
}
void v2_probe_nextlvl_write(uint16_t obj, uint16_t pc, uint16_t addr, uint16_t val, const uint8_t* shadow) {
    if (addr == DS_LEVEL_LOAD) {
        // v2_dbg_pre_vm_iter: engine/loop.h
        fprintf(stderr, "V2-NEXTLVL: f%d obj=%02X pc=%04X val=%04X (level=%04X)\n",
                v2_dbg_pre_vm_iter, obj, pc,
                val, *(uint16_t*)(shadow + DS_LEVEL));
    }
}

// sub_12ab8 (the segments' allocation and the first chunks): chunk 2 — the password table — is decompressed.
void v2_probe_pwd_table(uint8_t* s) {
    // V2_PWD_DUMP=1: dump the password table (37 levels × 4 bytes at
    // ds:0x85A5..0x8639; orig sub_12829 reads them with mask 0x7F → ASCII).
    // Handy when planning record.sh scenarios that need level passwords.
    if (getenv("V2_PWD_DUMP")) {
        fprintf(stderr, "V2-PWD-TABLE:\n");
        for (int lvl = 0; lvl < 37; lvl++) {
            uint16_t off = 0x85A5 + lvl * 4;
            char pw[5] = {0};
            for (int i = 0; i < 4; i++) pw[i] = s[off + i] & 0x7F;
            fprintf(stderr, "  level %2d (0x%02X): '%c%c%c%c'  raw=%02X %02X %02X %02X\n",
                lvl, lvl, pw[0], pw[1], pw[2], pw[3],
                s[off], s[off+1], s[off+2], s[off+3]);
        }
    }
}
