// v2_ail_native.h — what v2_ail_native.cpp gives the other modules: the NATIVE sequencer, a line-by-line port of
// SBPFM.ADV. Every function carries its blob address (the last hex number of its name) and, where it serves an AIL
// function code, the code (fnXX); the state lives in this instance's own copy of the blob image.
#pragma once
#include <cstdint>

// ---------------------------------------------------------------------------------------------------------------------
// The instance: the blob image, its port hooks (the unit judge's OUT capture and the real OPL feed), its far memory
// ---------------------------------------------------------------------------------------------------------------------
typedef void (*nat_out_fn)(uint16_t port, uint8_t val);
typedef uint8_t (*nat_in_fn)(uint16_t port);

extern "C" void v2_ailnat_load(const uint8_t* blob, uint32_t size);
extern "C" void v2_ailnat_set_io(nat_out_fn o, nat_in_fn i);
extern "C" void v2_ailnat_map_segment(uint16_t para, uint8_t* ptr, uint32_t size);   // far memory: a paragraph range of host memory
extern "C" void v2_ailnat_set_self_seg(uint16_t seg);   // the code segment the blob records as its own (fn64 stores cs)
extern "C" uint16_t v2_ailnat_last_dx(void);            // dx of the last call (far values return in dx:ax)
extern "C" uint8_t* v2_ailnat_data();                   // the driver's resident memory (code + live data): a block of the state image

// ---------------------------------------------------------------------------------------------------------------------
// The AIL functions, by code
// ---------------------------------------------------------------------------------------------------------------------
extern "C" uint16_t v2_ailnat_fn64_desc_27C8(void);
extern "C" uint16_t v2_ailnat_fn65_probe_140E(uint16_t io);
extern "C" void v2_ailnat_fn66_install_35D8(uint16_t io);
extern "C" void v2_ailnat_timer_tick_331E(void);                      // fn67: the timer tick
extern "C" void v2_ailnat_fn68_uninstall_3709(uint16_t x, uint16_t y);
extern "C" uint16_t v2_ailnat_fn96_state_size_3797(void);
extern "C" uint16_t v2_ailnat_fn97_register_37F6(uint16_t seq_off, uint16_t seq_seg, uint16_t index, uint16_t st_off, uint16_t st_seg, uint16_t tbl_off, uint16_t tbl_seg);
extern "C" void v2_ailnat_release_handle_393C(uint16_t handle_off);   // fn98
extern "C" uint16_t v2_ailnat_fn99_cache_size_16D9(void);
extern "C" void v2_ailnat_fn9A_set_cache_16F0(uint16_t off, uint16_t seg, uint16_t size);
extern "C" uint16_t v2_ailnat_fn9B_timbre_request_1736(uint16_t handle);
extern "C" void v2_ailnat_fn9C_load_timbre_18DB(uint16_t bank, uint16_t patch, uint16_t off, uint16_t seg);
extern "C" void v2_ailnat_fn9D_lock_161C(uint16_t bank, uint16_t patch);
extern "C" void v2_ailnat_fn9E_unlock_1662(uint16_t bank, uint16_t patch);
extern "C" uint16_t v2_ailnat_fn9F_cache_off_16A8(uint16_t bank, uint16_t patch);
extern "C" void v2_ailnat_fnAA_start_3980(uint16_t handle);
extern "C" void v2_ailnat_fnAB_stop_3A15(uint16_t handle);
extern "C" void v2_ailnat_fnAD_resume_3A5B(uint16_t handle);
extern "C" uint16_t v2_ailnat_fnAE_status_3A9E(uint16_t handle);
extern "C" uint16_t v2_ailnat_fnAF_get_volume_3C57(uint16_t handle);
extern "C" uint16_t v2_ailnat_fnB0_get_tempo_3C31(uint16_t handle);
extern "C" void v2_ailnat_fnB1_set_volume_3CF1(uint16_t handle, uint16_t target, uint16_t ms);
extern "C" void v2_ailnat_fnB2_set_tempo_3C7D(uint16_t handle, uint16_t target, uint16_t ms);
extern "C" uint16_t v2_ailnat_fnB3_get_beat_3AC4(uint16_t handle);
extern "C" uint16_t v2_ailnat_fnB4_get_measure_3AEA(uint16_t handle);
extern "C" void v2_ailnat_fnB5_branch_3B69(uint16_t handle, uint16_t id);
extern "C" uint16_t v2_ailnat_fnB6_get_ctl_3D6E(uint16_t handle, uint16_t ch, uint16_t ctl);
extern "C" void v2_ailnat_fnB7_set_ctl_3DB1(uint16_t handle, uint16_t ch, uint16_t ctl, uint16_t val);
extern "C" uint16_t v2_ailnat_fnB9_note_count_3DE6(uint16_t handle, uint16_t ch);
extern "C" void v2_ailnat_midi_2629(uint16_t status, uint16_t d1, uint16_t d2);   // fnBA
extern "C" void v2_ailnat_fnBB_stub_280A(void);
extern "C" void v2_ailnat_fnBC_stub_280F(void);
extern "C" void v2_ailnat_fnBD_set_cb_37AE(uint16_t cb_off, uint16_t cb_seg, uint16_t caller_ds);
extern "C" void v2_ailnat_clear_cb_37D4(void);                        // fnBE
extern "C" uint16_t v2_ailnat_lock_channel_3E20(void);                // fnBF
extern "C" void v2_ailnat_fnC0_set_map_3B10(uint16_t handle, uint16_t ch, uint16_t newch);
extern "C" void v2_ailnat_release_channel_3EA3(uint16_t ch_plus_1);   // fnC1
extern "C" uint16_t v2_ailnat_fnC2_get_map_3B3C(uint16_t handle, uint16_t ch);

// V2_AILNAT_SELFTEST=1 (after the AIL boot): randomized unit sweeps of each ported function against the interpreter
// on an identical data image; any mismatch is fatal-loud.
extern "C" int v2_ailnat_selftest(void);
