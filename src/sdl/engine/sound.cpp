// sound.cpp — the game's sound calls: music and effects through the AIL bridge.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include "engine/sound.h"
#include "debug/probes.h"
#include "engine/fntest.h"
#include "engine/loop.h"
#include "engine/memory.h"
#include "engine/resources.h"
#include "render.h"
#include "v2_ail.h"
#include "v2_callcount.h"   // M1 call-parity (#65)
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_mt32.h"   // UX stage 11: the MT-32 world (the track and note hooks)
#include "v2_snes_sound.h"   // UX stage 10: the SNES DE sound option (hooks below)
#include "v2_ui.h"
#include "verify/sfx_audit.h"

// #79: sound is the native interpreted driver (v2_ail) — the only sound path. The SDL / adlmidi sound API of
// audio_device.cpp and its per-side AudioPools (audio_device.h), which these calls went to before, are gone. In test mode the
// mirror makes no audio output, but its slot tracking continues for the DS verify.

// True while inside v2_vm_replay_anim_cmd — suppresses side effects from v2
// handlers via fx:: wrappers. Side-effect impls themselves don't know about
// this flag — only fx:: wrappers route through it. This keeps verify concerns
// out of production code (sub_177bb_v2, sub_176bd_v2, etc.).
thread_local bool v2_in_replay_anim = false;

// ============================================================================
// V2 sound state — mirror of orig sound bookkeeping for adlmidi/audio_device.cpp.
//
// Orig (vikings.exe_seg000.cpp):
//   - std::map<uint32_t,uint32_t> chunk_sizes — keyed by linear address (seg<<4)+offset.
//     Populated in read_chunk (sub_10982) line 1266.
//   - static int id_music inside sub_176bd — tracks current music player num.
//
// In V2_ONLY mode the orig sub_10982 doesn't run, so v2_chunk_sizes_by_seg is
// populated by v2_read_chunk callers when loading sound chunks. Lookup is by
// segment value (start offset is always 0 for sound chunks per orig sub_12ab8).
//
// In test mode v2 sound calls are no-ops (orig handles real sound emission).
// ============================================================================
std::map<uint16_t, uint32_t> v2_chunk_sizes_by_seg;
static int v2_id_music = 0;  // 0 = no music (matches handle convention: 0/0xFFFF reserved)

// Resolve a sound segment value to (pointer-into-shadow, recorded-size).
// Returns nullptr if seg is outside the v2_vm_shadow_sound window.
static uint8_t* v2_resolve_snd_seg(const uint8_t* s, uint16_t seg, uint32_t* out_size) {
    uint16_t snd_base = v2gs(s).seg_sound_base();
    uint32_t off = (uint32_t)(uint16_t)(seg - snd_base) * 16;
    if (off >= V2_SOUND_SHADOW_SIZE) {
        if (out_size) *out_size = 0;
        return nullptr;
    }
    if (out_size) {
        auto it = v2_chunk_sizes_by_seg.find(seg);
        *out_size = (it != v2_chunk_sizes_by_seg.end()) ? it->second : 0;
    }
    return v2_vm_shadow_sound + off;
}

// orig sub_176bd SDL inline (vikings.exe_seg000.cpp:15900-15915).
// Plays MUSIC track from segment bx_seg as default sequence (-1).
// Symmetric with sub_177bb pattern: V2_ONLY → real producer; test mode →
// muted reservation. Both modes use deterministic handle so orig (real) and v2
// (muted) reserve slots with matching handles → ds:0x990C matches in shadow.
// v2 music play — native driver chain (fn97 register + timbres + fnAA).
static void v2_music_play_176bd_v2(uint8_t* s, uint16_t bx_seg) {
    // unit-world symmetry with the orig-side fntest RETN gate (#79)
    if (v2_fntest_running) return;
    uint32_t size = 0;
    uint8_t* xmidi = v2_resolve_snd_seg(s, bx_seg, &size);
    if (!xmidi || size == 0) return;
    // --- #61 native AIL path (V2_NATIVE_AIL=1, V2_ONLY) -----------------
    // Replays the EXACT orig sub_176bd tail on the interpreted Miles driver:
    // fn97 → handle → [990C]; fn9B/17512/fn9C timbre loop; fnAA. Music call
    // sites use ax=0, si=0 (verified: sub_178d6 eip 0x78E1-0x78EB and the
    // sub_17561 GM site both pass ax=0, si=0).
    if (v2_ail_native_on()) {
        // DS paragraph for the fn97 state far pointer. In V2_ONLY the whole
        // pipeline runs with ds_val=0 (no m2c world), but the driver treats a
        // ZERO state segment as "slot free" (fn67 scan: cmp [slot.seg],0 →
        // skip) — registrations pile up and the scan walks off the slot
        // table. Use the REAL data-segment paragraph of the ported EXE:
        // seg004 sits at m2c::m+0x19F00 (_data.cpp) → paragraph 0x19F0.
        uint16_t ail_ds = v2_current_ds_val ? v2_current_ds_val : 0x19F0;
        uint16_t snd_base = v2gs(s).seg_sound_base();
        uint32_t blob_size = 0, bank_size = 0;
        {   auto it = v2_chunk_sizes_by_seg.find(snd_base);
            if (it != v2_chunk_sizes_by_seg.end()) blob_size = it->second;
            uint16_t bank_seg = v2gs(s).seg_sound3();
            auto ib = v2_chunk_sizes_by_seg.find(bank_seg);
            if (ib != v2_chunk_sizes_by_seg.end()) bank_size = ib->second; }
        fprintf(stderr, "V2-AIL-MUSIC-PLAY: bx_seg=%04X ds_val=%04X blob=%u bank=%u\n",
                bx_seg, ail_ds, blob_size, bank_size);
        if (v2_ail_boot(s, v2_vm_shadow_sound, V2_SOUND_SHADOW_SIZE,
                        ail_ds, blob_size, bank_size)) {
            // NO stop before the start. The orig sub_176bd tail registers a
            // new sequence directly (eip 0x76BD+: pushf/cli/fn97 — no stop
            // call); the stop that precedes a restart comes from the
            // sub_17912 transition chain SEPARATELY, hundreds of fn67 ticks
            // earlier — the note-off queue (blob 0x33EE, drained by ticks)
            // settles in between. Gluing fnAB/fn98 right before fn97 (an
            // earlier invention here) restarted the track over undrained
            // voice state: the allocator laid voices out differently and the
            // 4-op Connection-Select (0x104) pattern changed — audibly wrong
            // instruments versus the DOSBox reference.
            uint16_t h = v2_ail_seq_start(s, v2_vm_shadow_sound, V2_SOUND_SHADOW_SIZE,
                                          ail_ds, bx_seg, /*seq*/0, /*si*/0);
            v2_id_music = (h != 0xFFFF) ? (int)h : 0;
#ifdef V2_ONLY
            // MUSIC VOL (2026-09-11): the sequence volume of the track just started;
            // nothing at 100 %, so the default keeps the original's call stream
            { const int p = v2_options.music_volume.load();
              { static int tr = -1; if (tr < 0) { const char* e = getenv("V2_VOL_TRACE"); tr = (e && e[0] == '1') ? 1 : 0; }
                if (tr) fprintf(stderr, "V2-VOL: music start handle %04X, MUSIC VOL %d%%\n", h, p); }
              if (h != 0xFFFF && p != 100) v2_ail_seq_set_volume(s, h, (uint16_t)(p < 0 ? 0 : p > 100 ? 100 : p)); }
#endif
            return;
        }
        // native boot failed → no audible fallback anymore (#79)
    }
    fprintf(stderr, "V2-MUSIC: native driver not booted — music start dropped\n");
}

// orig sub_177bb SDL inline (vikings.exe_seg000.cpp:15905-15909).
// Plays SFX/sequence ax_seq from segment ds:0x2E6D (sound bank).
// Uses deterministic handle from audit infra so DS slot bytes match between
// orig (real_ds) and v2 (shadow_ds) without copying. In test mode, mute=true
// so v2 only reserves slot tracking — orig handles real audio output.
// Returns the deterministic handle.
// "Production" impl — no replay knowledge. v2 callers go through fx::play_sfx.
static int v2_sfx_play_177bb_v2(uint8_t* s, uint16_t ax_seq);
// Forward decl — fx::stop_all_sfx wraps this (full impl after fx:: namespace).
static void v2_seq_stop_all_17912_v2(uint8_t* s);

// =====================================================================
// fx:: — single point of replay-aware side-effect dispatch for v2.
// All v2 code paths that produce side effects (audio, audit, music) MUST
// route through fx:: wrappers. Side-effect impls (v2_sfx_play_177bb_v2 etc.) have
// NO replay knowledge — that concern lives only here. Adding a new side
// effect = add a new fx:: wrapper that gates and delegates to impl.
//
// Replay context (v2_in_replay_anim=true) is set by v2_vm_replay_anim_cmd
// when running v2 handlers for verification. Side effects are skipped because:
//   - For audio: orig already produces the real audio; replay is for DS
//     verification only, not a second playback.
//   - For audit: counters would double-increment, breaking deterministic
//     handle hashes (caused AUDIT-FRAME-DIVERGE divergence in task #103).
// =====================================================================
namespace fx {
    // Play SFX. Audit log fires INSIDE v2_sfx_play_177bb_v2 (mirror of orig sub_177bb
    // internal hook), so both wrappers automatically log. Returns deterministic
    // handle (0 if skipped via replay context).
    int play_sfx(uint8_t* shadow, uint16_t seq, uint16_t obj) {
        (void)obj; // audit reads obj from ds:0x42 inside v2_sfx_play_177bb_v2
        if (v2_in_replay_anim) return 0;
        return v2_sfx_play_177bb_v2(shadow, seq);
    }
    // Backward-compat alias — both wrappers identical now (audit moved into
    // v2_sfx_play_177bb_v2). Kept distinct name for call-site clarity (inventory/
    // pause/transition sites historically used _no_audit).
    void play_sfx_no_audit(uint8_t* shadow, uint16_t seq) {
        if (v2_in_replay_anim) return;
        v2_sfx_play_177bb_v2(shadow, seq);
    }
    void play_music(uint8_t* shadow, uint16_t bx_seg) {
        if (v2_in_replay_anim) return;
        v2_music_play_176bd_v2(shadow, bx_seg);
    }
    void stop_all_sfx(uint8_t* shadow) {
        if (v2_in_replay_anim) return;
        v2_seq_stop_all_17912_v2(shadow);
    }
}

static int v2_sfx_play_177bb_v2(uint8_t* s, uint16_t ax_seq) {
    // unit-world symmetry with the orig-side fntest RETN gate (#79)
    if (v2_fntest_running) return 0;
    // orig sub_177bb entry eip 0x77BD: TEST ds:304h, 0FFFFh; JNZ drop — the
    // WHOLE body (audit hook, play, slot bookkeeping) sits behind the SFX-mute
    // gate. Mirror it first so muted fires neither log nor touch DS slots.
    if (v2gs(s).sfx_mute() != 0) { v2_snes_sys_id_hint = -1; return -1; }
    if (v2_snes_sound_enabled()) {                       // UX stage 10: the console's $88E5 — function 3 (id, FFFF, volume)
        // Every id the PC passes here is a PC number: the scripts' effects are XMIDI
        // sequence numbers (0x05..0x5D) that chunk 0x317 maps to the console's
        // sequences (0x80..), the PC's system clicks (0..4, played by the pause /
        // inventory / password screens) become the console's: 0 = a menu opening
        // ($8435 / $EF1A: the looping effects stop, 0xE7), 1 = the item cursor moving
        // ($F103..: 0xC4; the inventory's viking switch sets the 0x83 hint itself),
        // 2 = an item placed ($F26D: 0x83), 3 / 4 = the trash slot ($F265: 0xDF).
        // An id of 0x80+ (none today) would pass through as the console's own.
        int id = ax_seq & 0xFF;
        if (id < 0x80) {
            if (v2_snes_sys_id_hint >= 0) id = v2_snes_sys_id_hint;
            else switch (id) {
            case 0:  id = -1; v2_snes_snd_menu_open(); break;
            case 1:  id = 0xC4; break;
            case 2:  id = 0x83; break;
            case 3: case 4: id = 0xDF; break;
            default: {                              // a script's effect: the PC number -> the console's sequence (chunk 0x317)
                int m = v2_snes_sfx_map(id);
                id = m ? m : -1;                    // no twin -> silence, never a song (the ids below 0x80 are the songs)
                break; }
            }
        }
        { static int _tr = -1; if (_tr < 0) { const char* e = getenv("V2_SNESSND_TRACE"); _tr = (e && e[0] == '1') ? 1 : 0; }
          if (_tr) fprintf(stderr, "V2-SNESSND-HOOK: f%d seq=%04X -> id=%d (hint %d, vol hint %d)\n",
                           v2_dbg_pre_vm_iter, ax_seq, id, v2_snes_sys_id_hint, v2_snes_sfx_vol_hint); }
        if (id >= 0 && id < 0x100) {
            int vol = v2_snes_sfx_vol_hint;
            if (vol < 0) vol = (id == 0x83) ? 0x50 : 0x60;   // $88D4: 0x50 for 0x83, else 0x60
            v2_snes_snd_play_sfx((uint8_t)id, (uint8_t)vol);
        }
    }
    v2_snes_sfx_vol_hint = -1;
    v2_snes_sys_id_hint = -1;
    uint16_t bx_seg = v2gs(s).seg_sound2();
    uint32_t size = 0;
    uint8_t* xmidi = v2_resolve_snd_seg(s, bx_seg, &size);
    if (!xmidi || size == 0) {
        fprintf(stderr, "V2-SFX-FAIL: seq=%u bx_seg=%04X xmidi=%p size=%u (chunk_sizes_by_seg miss?)\n",
            ax_seq, bx_seg, (void*)xmidi, size);
        return -1;
    }
    // Compute deterministic handle: same input on orig + v2 → same handle.
    // obj from VM context (cur_obj = ds[0x42]).
    // v2_dbg_pre_vm_iter: engine/loop.h
    uint16_t obj = v2gs(s).cur_obj();
    int fire_idx = v2_audit_v2_next_fire_idx(obj);
    uint16_t handle = v2_audit_compute_handle(ax_seq, obj, v2_dbg_pre_vm_iter, fire_idx);
    // Audit log: mirror orig sub_177bb internal audit hook (seg000:16352).
    // Orig logs from inside sub_177bb so all callers (op_sound + pause/inventory/
    // transition mirror sites) get audited. v2 must do the same here, NOT at
    // wrapper level (fx::play_sfx vs play_sfx_no_audit), to capture all paths.
    // Without this, audit shows false "missing in v2" for seq=0x00/0x01 fired
    // by pause entry / sub_11cbb arrow handlers via play_sfx_no_audit.
    v2_audit_log_sfx(1 /* v2 */, ax_seq, obj);
    // #61 native AIL: exact sub_177bb tail on the interpreted driver — the
    // slot scan/status/release/reuse logic AND the DS slot words are the
    // driver chain's own; skip the SDL pool entirely.
    if (v2_ail_native_on() && v2_ail_booted()) {
        uint16_t ail_ds = v2_current_ds_val ? v2_current_ds_val : 0x19F0;
        uint16_t h = v2_ail_sfx_play(s, v2_vm_shadow_sound, V2_SOUND_SHADOW_SIZE,
                                     ail_ds, ax_seq);
        return (h != 0xFFFF) ? (int)h : -1;
    }
    // #79: the SDL pool playback + deterministic-handle slot store are gone —
    // the native driver chain above is the only producer and owns the DS
    // slot words itself.
    (void)xmidi; (void)size; (void)handle;
    fprintf(stderr, "V2-SFX: native driver not booted — SFX %u dropped\n", ax_seq);
    return -1;
}

// orig sub_178d6 (vikings.exe_seg000.cpp:16062): if music not muted, replay it.
// op_D5 music start — both worlds drive the same native chain.
void v2_music_start_178d6_v2(uint8_t* s) {
    if (v2gs(s).music_mute() != 0) return;  // music muted/off
    uint16_t bx_seg = v2gs(s).seg_sound();
    fx::play_music(s, bx_seg);
}

// orig sub_17912 mirror (vikings.exe_seg000.cpp:16304-16350).
// Per-slot stop + DS clear. Now matches orig (m2c port previously bypassed
// the assembly via early RETN; both orig and v2 now execute the per-slot stop).
//
// Logic (eips 0x7912-0x7973):
//   if (ds:0x302 != 0 && ds:0x304 != 0) return;      // both muted → ret
//   si = (ds:0x25B9 == 1) ? 2 : 0;                    // skip slot 0 (music) if 25B9==1
//   for si=si_start; si < 0xA; si += 2:
//     if [si-66F4] != FFFF:
//       AIL_stop_sequence(handle)   → SDL: stop_xmidi_external(handle)
//       AIL_release_sequence(handle) → SDL: no-op (stop already releases)
//       [si-66F4] = FFFF; [si-66EA] = FFFF
// "Production" impl — no replay knowledge. v2 callers go through fx::stop_all_sfx.
static void v2_seq_stop_all_17912_v2(uint8_t* s) {
    if (v2gs(s).music_mute() != 0 && v2gs(s).sfx_mute() != 0) return;
    uint16_t si = (v2gs(s).snd_flag_b() == 1) ? 2 : 0;
#ifndef HEADLESS
    v2_mt32_note_stop_all(si, *(uint16_t*)(s + 0x990C));   // UX stage 11: the MT-32 world's slot 0 (the preload handle the FM world never had)
#endif
    while ((int16_t)si < 0x0A) {
        uint16_t handle_off = (uint16_t)(si - 0x66F4); // wraps to 0x990C+
        uint16_t handle = *(uint16_t*)(s + handle_off);
        if (handle != 0xFFFF) {
            // #61 native AIL: every slot is driver-owned — stop through the
            // orig fnAB/fn98 chain (which also clears the DS slot words).
            if (v2_ail_native_on() && v2_ail_booted()) {
                if (si == 0 && (int)handle == v2_id_music) v2_id_music = 0;
                v2_ail_seq_stop_slot(s, si);
                si += 2;
                continue;
            }
            // not-booted path (unit world / pre-boot): DS bookkeeping only —
            // mirrors the orig loop whose fnAB/fn98 CALLFs are deaf there.
            if (si == 0 && (int)handle == v2_id_music) v2_id_music = 0;
            *(uint16_t*)(s + handle_off) = 0xFFFF;
            *(uint16_t*)(s + (uint16_t)(si - 0x66EA)) = 0xFFFF;
        }
        si += 2;
    }
}
// (#84) unit sub_17749/sub_1774f pair-diff: a call wrapper of the music
// dispatcher mirror.
void v2_fntest_call_music_dispatch(uint8_t* shadow, uint16_t off) {
    v2_music_dispatch(shadow, off);
}
// #61 bridge getter: the real-world AIL instance needs the m2c DS paragraph.
uint16_t v2_ail_get_real_ds(void) { return v2_current_ds_val; }

// (#61) native AIL: the driver timer tick is v2_ail_tick() (fn67 on the
// interpreted blob), pumped by v2_nopl_pump from frame_begin/blocking-loop.

// sub_108c8 (seg000): Sound state toggle + cleanup.
// Verified with seg000 lines 2894-2953.
// DS writes: byte_3166B (ds:0x918B), word_287E4 (ds:0x0304), sound handles (ds:0x990E-0x9914),
//            byte_3167E (ds:0x919E), word_287E2 (ds:0x0302).
void v2_audio_tick_108c8(uint8_t* s) {
    v2_cc_v2_hit(15);   // M1 call-parity CC_108C8 (#65)
    uint16_t ax = v2gs(s).music_mute() & v2gs(s).sfx_mute();  // word_287E2 & word_287E4
    if (ax & 0x8000) return;                                              // TEST ax, 8000h; JNZ ret
    V2_WRITE_91A4_SHAD(sdl_spec_get(DS_KEY_ALT), "v2:sub_108c8");
    v2gs(s).spec_key_s_b(sdl_spec_get(0x918B));  // SDL S — exact orig INT9
    if (v2gs(s).key_alt_b() != 1) return;        // CMP byte_31684, 1; JNZ ret
    if (v2gs(s).spec_key_s_b() == 1) {              // CMP byte_3166B, 1; JNZ skip
        v2gs(s).spec_key_s_b(0);                                                   // MOV byte_3166B, 0
        v2gs(s).sfx_mute_lobref() ^= 1;                                                  // XOR byte ptr word_287E4, 1
        if (v2_snes_sound_enabled()) v2_snes_snd_set_sfx_on(v2gs(s).sfx_mute() == 0);   // UX stage 10: $0304 mirror
        if (v2gs(s).sfx_mute_lobref() != 0) {                                           // JZ skips stop → do stop when nonzero
            // Mute toggled ON: stop SFX channels. Orig eip 0x8F5-0x933: per
            // occupied slot fnAB (1c79f) + fn98 (1c769) + FFFF/FFFF words —
            // the exact v2_ail_seq_stop_slot body in native mode.
            for (uint16_t si = 2; si < 0x0A; si += 2) {
                uint16_t h_off = (uint16_t)(si - 0x66F4);
                uint16_t handle = *(uint16_t*)(s + h_off);
                if (handle != 0xFFFF) {
                    if (v2_ail_native_on() && v2_ail_booted()) {
                        v2_ail_seq_stop_slot(s, si);
                        continue;
                    }
                    ;  // #79: pool stop gone — native chain owns stops
                    *(uint16_t*)(s + h_off) = 0xFFFF;                    // clear handle
                    *(uint16_t*)(s + (uint16_t)(si - 0x66EA)) = 0xFFFF; // clear sequence
                }
            }
        }
    }
    // loc_10935: music toggle
    v2gs(s).spec_key_m_b(sdl_spec_get(0x919E));  // SDL M — exact orig INT9
    if (v2gs(s).spec_key_m_b() != 1) return;        // CMP byte_3167E, 1; JNZ ret
    v2gs(s).spec_key_m_b(0);                                                       // MOV byte_3167E, 0
    v2gs(s).music_mute_lobref() ^= 1;                                                      // XOR byte ptr word_287E2, 1
    if (v2_snes_sound_enabled()) v2_snes_snd_set_music_on(v2gs(s).music_mute() == 0);   // UX stage 10: $0302 mirror
    if (v2gs(s).music_mute_lobref() != 0) {                                                 // JNZ loc_10959 (music STOP path)
        // loc_10959: music OFF. Skip if bit 15 set.
        if (!(v2gs(s).music_mute() & 0x8000)) {
            // Orig eip 0x961-0x97B: fnAB + fn98 on [990C] WITHOUT clearing
            // the slot words (unmute restarts via 176bd and overwrites).
            if (v2_ail_booted()) v2_ail_music_mute_stop(s);
            // not-booted: orig fnAB/fn98 are deaf too — nothing to mirror
        }
    } else {                                                              // music ON path
        // sub_176BD(si=0, ax=0, bx=word_2B34B): play music with sequence from ds:0x2E6B
        // (orig fall-through path at eip 0x947). v2_music_play_176bd_v2 handles SDL replacement
        // and updates v2_id_music + dontstop.
        uint16_t bx_seg = v2gs(s).seg_sound();  // word_2B34B at ds:0x2E6B
        fx::play_music(s, bx_seg);
    }
}

// sub_17512 (seg000): Sound driver XMI buffer setup. No DS writes to game state.
// Verified with seg000 lines 15271+. PUSH si; es=ds:2E6F; di=FFFA; MOVSW to es segment.
[[maybe_unused]] static void v2_snd_xmi_setup_17512(uint8_t* /*s*/) {
    // Sound buffer copy to AIL driver segment — no game DS writes
}

// UX stage 10: the SNES sound module reads its chunks through a scratch
// ds_ctx — the loader's DS side effects (chunk header, decomp size, evac
// mirror) land in a private 64 KB buffer, never in the game's DS.
uint32_t v2_snd_read_chunk(uint16_t cid, uint8_t* dest, uint32_t max) {
    static uint8_t* scratch = nullptr;
    if (!scratch) { scratch = (uint8_t*)calloc(1, 0x10000); if (!scratch) return 0; }
    return v2_read_chunk(cid, dest, max, scratch);
}

// sub_17561: AIL sound driver init.
// Original: complex AIL library initialization (sub_1C75D, sub_1C763, etc.)
// For v2: sound handled by SDL wrappers, AIL not used.
void v2_ail_init_17561(uint8_t* s) {
    // sub_17561: AIL sound driver init. Verified with seg000 lines 17057-17149.
    // Every DS write replicated instruction-by-instruction.

    // 1. ds:A39Ah = 0 (entry)
    v2gs(s).ail_init_done(0);
    // 2. ds:A378h = 0
    v2gs(s).ail_music_state(0);
    // 3. CALLF sub_1C1EA — AIL startup detect. NOP for v2.

    // 4. Sound check: (ds:302 & ds:304) & 0x8000
    if ((v2gs(s).music_mute() & v2gs(s).sfx_mute()) & 0x8000) {
        // Sound disabled → loc_17693: just set ds:A39A = 1 and return
        v2gs(s).ail_init_done(1);
        return;
    }

    // Sound enabled path (loc_17581):
    // 5. sub_1C537(ds:992C, ds:992A) → ds:98E6 = driver handle
    //    Original returns non-0xFFFF. V2: handle excluded from verify.
    // 6. If handle == 0xFFFF → failure (loc_17679)
    //    In practice: always succeeds in original game.

    // 7. sub_1C5EF(handle) → ds:98EA = dx (GTL segment), ds:98E8 = ax (GTL offset)
    v2gs(s).sound_field_8ea(0xFFFF); // dx = 0xFFFF in practice

    // 8. sub_1C615 validation → ax = 1 (hardcoded in m2c). If 0 → failure.

    // 9. sub_1C76F(handle) → ds:9942 = ax = 0xE00 (hardcoded)
    v2gs(s).sound_field_942(0x0E00);

    // 10. ds:A39A = 1
    v2gs(s).ail_init_done(1);

    // 11. sub_10D96(bx=0xE00, ax=0) → DosMemAlloc → ds:9934 = segment
    v2gs(s).xmi_buf_ptr(v2_alloc_recorded_10d9f(0xE1));
    // 12. ds:9932 = 0
    v2gs(s).sound_init_932(0);

    // 13. CALLF sub_1C775 — AIL XMI buffer setup. NOP for v2.

    // 14. If ds:86B6h == 8 → ds:A378 = 1
    if (v2gs(s).sound_card() == 8) {
        v2gs(s).ail_music_state(1);
        // 15. If also ds:86B8h == 3 → decompress chunk 0x215, play music
        if (v2gs(s).music_card() == 3) {
            v2gs(s).ail_music_state(0);
            // INT 21h print string — NOP
            // Decompress chunk 0x215 → sound data segment ds:2E6B
            // For v2: chunk already loaded by v2_alloc_segments_12ab8 (sound chunk path)
            // Mirror orig sub_176bd(ax=0, bx=ds:2E6B, si=0) — play music
            fx::play_music(s, v2gs(s).seg_sound());
            v2gs(s).ail_music_state(1);
        }
    }
    // locret_17678: return (success)
}

// sub_1775d: load music track if changed. DS write: ds:0x25AF.
// Mirror of seg000:15959-15980 (eip 0x775d-0x7790). Decompresses new music chunk
// into es:di = ds:0x2E6B:0 via sub_10982; v2 writes shadow_sound + (es-snd_base)*16.
static void v2_music_load_1775d_helper(uint8_t* s) {
    if (v2gs(s).music_mute() & 0x8000) return;
    uint16_t new_track = v2gs(s).snd_track_w() & 0xFF;
    if (new_track == v2gs(s).music_track()) return;
    if (new_track == 0xFFFF) return;
    v2gs(s).music_track(new_track);
    uint16_t chunk_table_idx = new_track * 2;
    uint16_t chunk_rel = *(uint16_t*)(s + (uint16_t)(chunk_table_idx - 0x5C7C));
    uint16_t chunk_id = chunk_rel + v2gs(s).music_card();
    uint16_t snd_base = v2gs(s).seg_sound_base();
    uint16_t es_seg   = v2gs(s).seg_sound();
    uint32_t off = (uint32_t)((uint16_t)(es_seg - snd_base)) * 16;
    if (off < V2_SOUND_SHADOW_SIZE) {
        // ds_ctx = s: the fread header mirror ([2BB4]/[2BBC], class #46)
        // must land on the DS this helper operates on (in battle s IS the
        // global shadow; the unit runs it on a private image).
        uint32_t sz = v2_read_chunk(chunk_id, v2_vm_shadow_sound + off,
                                    V2_SOUND_SHADOW_SIZE - off, s);
        v2_chunk_sizes_by_seg[es_seg] = sz;
#ifndef HEADLESS
        v2_mt32_note_track(chunk_rel);   // UX stage 11: the MT-32 world loads the track's MT-32 variant (table[track]+3)
#endif
    }
}

// sub_178f1: fade music over 1000ms. Mirror of seg000:16286-16307 (eip 0x78f1-0x7910).
// Orig line-by-line:
//   17515: TEST ds:0x302, 0xFFFF      ; word_287E2 != 0 means music muted/off
//   17516: JNZ exit
//   [m2c port]: fade_music(1000)      ; SDL replacement INLINED into orig path
//   17517-17525: PUSHF; CLI; CALLF sub_1C7BD(0x3E8, 0, ds:0x990C, ds:0x98E6); POPF
//   17528: RETN
// IMPORTANT: orig seg000 path ALREADY calls fade_music(1000) at line 16295 (m2c-port
// addition INLINED into orig path). So in test mode, fade_music runs from orig.
// v2 mirror MUST NOT also call fade_music — would cause double-fade (volume reset
// glitch). The #ifdef V2_ONLY guards v2 from calling fade_music when orig also will.
static void v2_music_fade_178f1_helper(const uint8_t* s) {
    if (v2gs(s).music_mute() != 0) return;  // music muted/off (TEST + JNZ exit)
    // #61 native AIL: the orig fade is fnB1 (CALLF sub_1C7BD = mov ax,0B1h):
    // fnB1(drv, handle, 0, 0x3E8) — the DRIVER ramps the sequence volume to 0
    // over 1000 ms and silences itself. Exact chain.
    if (v2_ail_native_on() && v2_ail_booted()) {
        v2_ail_music_fade(const_cast<uint8_t*>(s));
        return;
    }
    // #79: no SDL fade anymore — the native fnB1 chain above is the only path.
}

// Music dispatch via off_3285A[ds:[type_byte] & 0xFF] — shared by sub_17749 (reads
// ds:0x25B7, called at level enter from sub_11080) and sub_1774f (reads ds:0x25B9,
// called at level exit from loc_10151 transition path).
//   case 0 → loc_17791: sub_1775d + sub_176bd (load + play)
//   case 1 → NOP
//   case 2 → sub_178f1 (fade out)
//   case 3 → sub_1775d (load only)
//   case 4 → NOP
void v2_music_dispatch(uint8_t* s, uint16_t type_byte_offset) {
    uint16_t snd_type = *(uint16_t*)(s + type_byte_offset) & 0xFF;
    fprintf(stderr, "V2-MUSIC-DISPATCH: off=%04X snd_type=%u 25B7=%02X 25B8=%02X 25B9=%02X 25AF=%04X 302=%04X\n",
        type_byte_offset, snd_type, v2gs(s).snd_type_b(), v2gs(s).snd_track_b(), v2gs(s).snd_flag_b(),
        v2gs(s).music_track(), v2gs(s).music_mute());
    switch (snd_type) {
        case 0:  // loc_17791: sub_1775d + sub_176bd
            if (v2gs(s).music_mute() & 0x8000) break;
            v2_music_load_1775d_helper(s);
            if (v2gs(s).music_mute() == 0) {
                fx::play_music(s, v2gs(s).seg_sound());
            }
            break;
        case 1:  // NOP (locret_177b1)
            break;
        case 2:  // sub_178f1: AIL fade music
            v2_music_fade_178f1_helper(s);
            break;
        case 3:  // sub_1775d: music track load only
            v2_music_load_1775d_helper(s);
            break;
        case 4:  // NOP (locret_177b1)
            break;
        default:
            printf("V2-WARN: music dispatch unknown type %d (offset=%04X)\n",
                   snd_type, type_byte_offset);
            break;
    }
}
