// v2_ail_driver.h — the sound driver's data, by the names of its source.
//
// The driver the game ships, SBPFM.ADV, is the Audio Interface Library's XMIDI.ASM assembled with YAMAHA.INC
// for the YMF262 of a Sound Blaster Pro 2 (the symbols YMF262 and SBPRO2). The library's author released its
// source to the public domain, as version 2.14; the names and the remarks below are that source's. The game's
// driver is an earlier revision of the two files than the published one: its data is declared as the source
// declares it — every address the port uses, the size of a sequence's state, the description table byte for
// byte — and its code differs in places (its detect_device has no test at 2x8, the change YAMAHA.INC dates
// 13-Nov-92; its get_beat_count and get_bar_count return the counts as they stand: there is no advance_count).
// The port (v2_ail_native.cpp) replicates the blob's code, not the source's; it keeps every variable where the
// driver has it — in its own code segment, a sequence's state where the game allocated it — and reads and
// writes them by these names.
//
// The addresses are not copied from a listing: they follow from the source's declarations, one after another,
// from two anchors — MIXADDR at 063Fh and sequence_state at 292Fh — and every address the port uses falls on a
// label by that count (127 of them; 8 as the source writes them: array0_init - 1, array1_init - 101h,
// V_channel + 3, prg_default - 1, the second words of cache_base, sequence_state and trigger_fn, a row of
// global_controls). The description table, the first thing YAMAHA.INC declares, comes out at 00C7h by the same
// count from MIXADDR: where describe_driver's lea ax,DDT has it.

#ifndef V2_AIL_DRIVER_H
#define V2_AIL_DRIVER_H

#include <cstdint>

namespace ail {

// The sizes the tables are declared with and the counts the loops run to (XMIDI.ASM, then YAMAHA.INC; of a
// conditional pair the one this build assembles). NUM_CONTROLS is the length of logged_ctrls.
enum : uint16_t {
    NUM_CHANS      = 16,   // # of MIDI channels
    MAX_NOTES      = 32,   // Max # of notes "on" simultaneously
    FOR_NEST       = 4,    // # of FOR loop nesting levels
    NSEQS          = 8,    // # of sequence handles available
    NUM_CONTROLS   = 9,    // the controllers the sequencer logs: $-logged_ctrls
    MAX_REC_CHAN   = 10,   // Max channel recognized by synths
    MAX_TRUE_CHAN  = 9,    // Max channel available for locking
    MIN_TRUE_CHAN  = 2,    // Min channel # (1-based)
    MAX_TIMBS      = 192,  // Max # of timbres in local cache
    NUM_VOICES     = 18,   // # of physical voices available
    NUM_4OP_VOICES = 6,
    NUM_SLOTS      = 20,   // # of virtual voices available
    IOWVAL         = 8,
};

// state_table (XMIDI.ASM): the state of one sequence, 208h bytes. A far pointer is two words, offset first.
struct state_table { enum : uint16_t {
    TIMB             = 0x000,   // dd
    RBRN             = 0x004,   // dd
    EVNT             = 0x008,   // dd
    EVNT_ptr         = 0x00C,   // dd
    cur_callback     = 0x010,   // dw
    ctrl_ptr         = 0x012,   // dd
    seq_handle       = 0x016,   // dw
    seq_started      = 0x018,   // dw
    status           = 0x01A,   // dw
    post_release     = 0x01C,   // dw
    interval_cnt     = 0x01E,   // dw
    note_count       = 0x020,   // dw
    vol_error        = 0x022,   // dw
    vol_percent      = 0x024,   // dw
    vol_target       = 0x026,   // dw
    vol_accum_l      = 0x028,   // dw
    vol_accum_h      = 0x02A,   // dw
    vol_period_l     = 0x02C,   // dw
    vol_period_h     = 0x02E,   // dw
    tempo_error      = 0x030,   // dw
    tempo_percent    = 0x032,   // dw
    tempo_target     = 0x034,   // dw
    tempo_accum_l    = 0x036,   // dw
    tempo_accum_h    = 0x038,   // dw
    tempo_period_l   = 0x03A,   // dw
    tempo_period_h   = 0x03C,   // dw
    beat_count       = 0x03E,   // dw
    measure_count    = 0x040,   // dw
    time_numerator   = 0x042,   // dw
    time_fraction_l  = 0x044,   // dw
    time_fraction_h  = 0x046,   // dw
    beat_fraction_l  = 0x048,   // dw
    beat_fraction_h  = 0x04A,   // dw
    time_per_beat_l  = 0x04C,   // dw
    time_per_beat_h  = 0x04E,   // dw
    FOR_ptrs         = 0x050,   // dd FOR_NEST
    FOR_loop_cnt     = 0x060,   // dw FOR_NEST
    chan_map         = 0x068,   // db NUM_CHANS
    chan_program     = 0x078,   // db NUM_CHANS
    chan_pitch_l     = 0x088,   // db NUM_CHANS
    chan_pitch_h     = 0x098,   // db NUM_CHANS
    chan_indirect    = 0x0A8,   // db NUM_CHANS
    chan_controls    = 0x0B8,   // ctrl_log
    note_chan        = 0x148,   // db MAX_NOTES
    note_num         = 0x168,   // db MAX_NOTES
    note_time_l      = 0x188,   // dw MAX_NOTES
    note_time_h      = 0x1C8,   // dw MAX_NOTES
    SIZE             = 0x208,
}; };

// ctrl_log (XMIDI.ASM): the logged controllers, a row of NUM_CHANS bytes each — chan_controls of a sequence's
// state and the driver's own global_controls.
struct ctrl_log { enum : uint16_t {
    PV               = 0x00,   // db NUM_CHANS
    MODUL            = 0x10,   // db NUM_CHANS
    PAN              = 0x20,   // db NUM_CHANS
    EXP              = 0x30,   // db NUM_CHANS
    SUS              = 0x40,   // db NUM_CHANS
    PBS              = 0x50,   // db NUM_CHANS
    C_LOCK           = 0x60,   // db NUM_CHANS
    C_PROT           = 0x70,   // db NUM_CHANS
    V_PROT           = 0x80,   // db NUM_CHANS
    SIZE             = 0x90,
}; };

// BNK (YAMAHA.INC): a timbre as the bank holds it — two operators; OPL3BNK goes on with the two more of a
// four-operator timbre.
struct BNK { enum : uint16_t {
    B_length         = 0x00,   // dw
    B_transpose      = 0x02,   // db
    B_mod_AVEKM      = 0x03,   // db  op_0 = FM modulator
    B_mod_KSLTL      = 0x04,   // db
    B_mod_AD         = 0x05,   // db
    B_mod_SR         = 0x06,   // db
    B_mod_WS         = 0x07,   // db
    B_fb_c           = 0x08,   // db
    B_car_AVEKM      = 0x09,   // db  op_1 = FM carrier
    B_car_KSLTL      = 0x0A,   // db
    B_car_AD         = 0x0B,   // db
    B_car_SR         = 0x0C,   // db
    B_car_WS         = 0x0D,   // db
    SIZE             = 0x0E,
}; };
struct OPL3BNK { enum : uint16_t {
    O_mod_AVEKM      = 0x0E,   // db  op_2
    O_mod_KSLTL      = 0x0F,   // db
    O_mod_AD         = 0x10,   // db
    O_mod_SR         = 0x11,   // db
    O_mod_WS         = 0x12,   // db
    O_fb_c           = 0x13,   // db
    O_car_AVEKM      = 0x14,   // db  op_3
    O_car_KSLTL      = 0x15,   // db
    O_car_AD         = 0x16,   // db
    O_car_SR         = 0x17,   // db
    O_car_WS         = 0x18,   // db
    SIZE             = 0x19,
}; };

// The driver's tables and variables at their addresses in the blob: the synthesizer's (YAMAHA.INC: the driver
// description table describe_driver returns, the constants, the variables), then the sequencer's (XMIDI.ASM).
// The remark is the declaration and what the source says of it.
enum : uint16_t {
    // YAMAHA.INC
    DDT              = 0x00C7,   // LABEL WORD
    min_API_version  = 0x00C7,   // dw 200  Minimum API version required = 2.00
    drvr_type        = 0x00C9,   // dw 3  Type 3: XMIDI emulation
    data_suffix      = 0x00CB,   // LABEL BYTE
    device_name_o    = 0x00CF,   // dw OFFSET devnames  Pointer to list of supported devices
    device_name_s    = 0x00D1,   // dw ?
    default_IO       = 0x00D3,   // LABEL WORD  Factory default I/O parameters
    default_IRQ      = 0x00D5,   // dw -1
    default_DMA      = 0x00D7,   // dw -1
    default_DRQ      = 0x00D9,   // dw -1
    service_rate     = 0x00DB,   // dw QUANT_RATE  Request 120 calls/second
    display_size     = 0x00DD,   // dw 0  No display
    devnames         = 0x00DF,   // LABEL BYTE
    freq_table       = 0x010D,   // dw ...
    note_octave      = 0x028D,   // db ...
    note_halftone    = 0x02ED,   // db ...
    array0_init      = 0x034D,   // db ...  01-0f
    array1_init      = 0x0442,   // db ...  01-0f
    vel_graph        = 0x0537,   // db ...
    op_0             = 0x0547,   // db ...
    op_1             = 0x0559,   // db ...
    op_index         = 0x056B,   // db ...
    op_array         = 0x058F,   // db ...
    voice_num        = 0x05B3,   // db ...
    voice_array      = 0x05C5,   // db ...
    op4_base         = 0x05D7,   // db ...
    alt_voice        = 0x05E9,   // db ...
    alt_op_0         = 0x05FB,   // db ...
    alt_op_1         = 0x060D,   // db ...
    conn_sel         = 0x061F,   // db ...
    op4_voice        = 0x0631,   // db 0,1,2,9,10,11
    carrier_01       = 0x0637,   // db 00b,01b,10b,01b
    carrier_23       = 0x063B,   // db 10b,10b,10b,11b
    MIXADDR          = 0x063F,   // dw ?
    MIXDATA          = 0x0641,   // dw ?
    DATA_OUT         = 0x0643,   // dw ?  IO_addr+1
    ADDR_STAT        = 0x0645,   // dw ?  IO_addr
    note_event_l     = 0x0647,   // dw ?  used for LRU counting
    note_event_h     = 0x0649,   // dw ?
    timb_hist_l      = 0x064B,   // dw MAX_TIMBS dup (?)  last note event count for LRU
    timb_hist_h      = 0x07CB,   // dw MAX_TIMBS dup (?)
    timb_offsets     = 0x094B,   // dw MAX_TIMBS dup (?)  offsets of resident timbres
    timb_bank        = 0x0ACB,   // db MAX_TIMBS dup (?)  GTR bank
    timb_num         = 0x0B8B,   // db MAX_TIMBS dup (?)  GTR #
    timb_attribs     = 0x0C4B,   // db MAX_TIMBS dup (?)  bit 7=in use 6=protected
    cache_base       = 0x0D0B,   // dd ?  timbre cache base addr
    cache_size       = 0x0D0F,   // dw ?  total cache size in bytes
    cache_end        = 0x0D11,   // dw ?  offset of first free byte
    TV_accum         = 0x0D13,   // dw ?  DDA accum for refresh timing
    pri_accum        = 0x0D15,   // dw ?  DDA accum for priority watch
    vol_update       = 0x0D17,   // db ?  0 | U_KSLTL
    rover_2op        = 0x0D18,   // dw ?  circular voice # counters
    rover_4op        = 0x0D1A,   // dw ?
    conn_shadow      = 0x0D1C,   // db ?  OPL3 Connection Select copy
    S_timbre_off     = 0x0D1D,   // dw NUM_SLOTS dup (?)  pointer to timbre in local cache
    S_timbre_seg     = 0x0D45,   // dw NUM_SLOTS dup (?)  ""
    S_duration       = 0x0D6D,   // dw NUM_SLOTS dup (?)  # of TV intervals left in keyon
    S_status         = 0x0D95,   // db NUM_SLOTS dup (?)  2=key off, 1=key on, 0=slot free
    S_type           = 0x0DA9,   // db NUM_SLOTS dup (?)  0=BNK, 1=TV inst, 2=TV effect, 3=OPL3
    S_voice          = 0x0DBD,   // db NUM_SLOTS dup (?)  YM3812 voice 0-8 or -1 assigned to slot
    S_channel        = 0x0DD1,   // db NUM_SLOTS dup (?)  MIDI channel owning slot
    S_note           = 0x0DE5,   // db NUM_SLOTS dup (?)  MIDI note # for slot's voice
    S_keynum         = 0x0DF9,   // db NUM_SLOTS dup (?)  MIDI key # before RBS translation
    S_transpose      = 0x0E0D,   // db NUM_SLOTS dup (?)  MIDI note transposition for slot
    S_velocity       = 0x0E21,   // db NUM_SLOTS dup (?)  keyon velocity for note
    S_sustain        = 0x0E35,   // db NUM_SLOTS dup (?)  note sustained if nonzero
    S_update         = 0x0E49,   // db NUM_SLOTS dup (?)  bit mask for YM3812 register updates
    S_KBF_shadow     = 0x0E5D,   // db NUM_SLOTS dup (?)  shadowed KON-BLOCK-FNUM(H) registers
    S_BLOCK          = 0x0E71,   // db NUM_SLOTS dup (?)  KON/BLOCK values
    S_FBC            = 0x0E85,   // db NUM_SLOTS dup (?)  YM3812 multi-purpose registers
    S_KSLTL_0        = 0x0E99,   // db NUM_SLOTS dup (?)
    S_KSLTL_1        = 0x0EAD,   // db NUM_SLOTS dup (?)
    S_AVEKM_0        = 0x0EC1,   // db NUM_SLOTS dup (?)
    S_AVEKM_1        = 0x0ED5,   // db NUM_SLOTS dup (?)
    S_AD_0           = 0x0EE9,   // db NUM_SLOTS dup (?)  YM3812 envelope registers
    S_AD_1           = 0x0EFD,   // db NUM_SLOTS dup (?)
    S_SR_0           = 0x0F11,   // db NUM_SLOTS dup (?)
    S_SR_1           = 0x0F25,   // db NUM_SLOTS dup (?)
    S_scale_01       = 0x0F39,   // db NUM_SLOTS dup (?)  level scaling flags for ops 0-1
    S_ws_val         = 0x0F4D,   // dw NUM_SLOTS dup (?)  YM3812 registers
    S_m1_val         = 0x0F75,   // dw NUM_SLOTS dup (?)  (declared in ALE.INC if TVFX enabled)
    S_m0_val         = 0x0F9D,   // dw NUM_SLOTS dup (?)
    S_fb_val         = 0x0FC5,   // dw NUM_SLOTS dup (?)
    S_p_val          = 0x0FED,   // dw NUM_SLOTS dup (?)
    S_v1_val         = 0x1015,   // dw NUM_SLOTS dup (?)
    S_v0_val         = 0x103D,   // dw NUM_SLOTS dup (?)
    S_f_val          = 0x1065,   // dw NUM_SLOTS dup (?)
    S_KSLTL_2        = 0x108D,   // db NUM_SLOTS dup (?)  YMF262 registers for operators 3-4
    S_KSLTL_3        = 0x10A1,   // db NUM_SLOTS dup (?)
    S_AVEKM_2        = 0x10B5,   // db NUM_SLOTS dup (?)
    S_AVEKM_3        = 0x10C9,   // db NUM_SLOTS dup (?)
    S_AD_2           = 0x10DD,   // db NUM_SLOTS dup (?)
    S_AD_3           = 0x10F1,   // db NUM_SLOTS dup (?)
    S_SR_2           = 0x1105,   // db NUM_SLOTS dup (?)
    S_SR_3           = 0x1119,   // db NUM_SLOTS dup (?)
    S_ws_val_2       = 0x112D,   // dw NUM_SLOTS dup (?)
    S_m3_val         = 0x1155,   // dw NUM_SLOTS dup (?)
    S_m2_val         = 0x117D,   // dw NUM_SLOTS dup (?)
    S_v3_val         = 0x11A5,   // dw NUM_SLOTS dup (?)
    S_v2_val         = 0x11CD,   // dw NUM_SLOTS dup (?)
    S_scale_23       = 0x11F5,   // db NUM_SLOTS dup (?)  level scaling flags for ops 2-3
    MIDI_vol         = 0x1209,   // db NUM_CHANS dup (?)  volume
    MIDI_pan         = 0x1219,   // db NUM_CHANS dup (?)  panpot
    MIDI_pitch_l     = 0x1229,   // db NUM_CHANS dup (?)  pitchwheel LSB
    MIDI_pitch_h     = 0x1239,   // db NUM_CHANS dup (?)  pitchwheel MSB
    MIDI_express     = 0x1249,   // db NUM_CHANS dup (?)  expression
    MIDI_mod         = 0x1259,   // db NUM_CHANS dup (?)  modulation
    MIDI_sus         = 0x1269,   // db NUM_CHANS dup (?)  HOLD1 pedal
    MIDI_vprot       = 0x1279,   // db NUM_CHANS dup (?)  voice protection
    MIDI_timbre      = 0x1289,   // db NUM_CHANS dup (?)  timbre cache index for each channel
    MIDI_bank        = 0x1299,   // db NUM_CHANS dup (?)  Patch Bank Select values
    MIDI_program     = 0x12A9,   // db NUM_CHANS dup (?)  program change # / channel
    RBS_timbres      = 0x12B9,   // db 128 dup (?)  RBS timbre offset cache
    MIDI_voices      = 0x1339,   // db NUM_CHANS dup (?)  # of voices assigned to channel
    V_channel        = 0x1349,   // db NUM_VOICES dup (?)  voice assigned to MIDI channel n or -1
    S_V_priority     = 0x135B,   // dw NUM_SLOTS dup (?)  adjusted voice priorities
    // XMIDI.ASM
    logged_ctrls     = 0x2814,   // LABEL BYTE  Controllers saved in state table
    ctrl_default     = 0x281D,   // LABEL BYTE  default controller/program change
    prg_default      = 0x2826,   // db 68,48,95,78  (Roland defaults)
    ctrl_hash        = 0x282F,   // db 256 dup (-1)  Controller offsets indexed for speed
    sequence_state   = 0x292F,   // dd NSEQS dup (?)
    sequence_count   = 0x294F,   // dw ?
    current_handle   = 0x2951,   // dw ?
    service_active   = 0x2953,   // dw ?
    trigger_ds       = 0x2955,   // dw ?
    trigger_fn       = 0x2957,   // dd ?
    global_shadow    = 0x295B,   // LABEL BYTE
    global_controls  = 0x295B,   // ctrl_log <?>
    global_program   = 0x29EB,   // db NUM_CHANS dup (?)
    global_pitch_l   = 0x29FB,   // db NUM_CHANS dup (?)
    global_pitch_h   = 0x2A0B,   // db NUM_CHANS dup (?)
    active_notes     = 0x2A1B,   // db NUM_CHANS dup (?)
    lock_status      = 0x2A2B,   // db NUM_CHANS dup (?)  bit 7: locked
    init_OK          = 0x2A3B,   // dw 0
};

// S_status: the phase of a slot (YAMAHA.INC).
enum : uint8_t {
    FREE         = 0x00,   // S_status[] phase equates
    KEYON        = 0x01,
    KEYOFF       = 0x02,
};

// S_type: the kind of the slot's timbre (YAMAHA.INC).
enum : uint8_t {
    BNK_INST     = 0x00,   // S_type[] equates
    TV_INST      = 0x01,
    TV_EFFECT    = 0x02,
    OPL3_INST    = 0x03,
};

// S_update: the register groups update_voice has to write (YAMAHA.INC).
enum : uint8_t {
    U_ALL_REGS   = 0xF9,   // Bit mask equates for S_update
    U_AVEKM      = 0x80,
    U_KSLTL      = 0x40,
    U_ADSR       = 0x20,
    U_WS         = 0x10,
    U_FBC        = 0x08,
    U_FREQ       = 0x01,
};

// state_table.status (AIL.INC).
enum : uint16_t {
    SEQ_STOPPED  = 0x0000,
    SEQ_PLAYING  = 0x0001,
    SEQ_DONE     = 0x0002,
};

// The controllers the driver knows by number: the XMIDI ones, then the MIDI controllers and Channel Mode messages (AIL.INC).
enum : uint8_t {
    CHAN_LOCK       = 0x6E,   // General XMIDI controllers
    CHAN_PROTECT    = 0x6F,
    VOICE_PROTECT   = 0x70,
    TIMBRE_PROTECT  = 0x71,
    PATCH_BANK_SEL  = 0x72,
    INDIRECT_C_PFX  = 0x73,
    FOR_LOOP        = 0x74,
    NEXT_LOOP       = 0x75,
    CLEAR_BEAT_BAR  = 0x76,
    CALLBACK_TRIG   = 0x77,
    SEQ_INDEX       = 0x78,
    MODULATION      = 0x01,   // MIDI controllers and Channel Mode
    PART_VOLUME     = 0x07,   // messages recognized by AIL drivers
    PANPOT          = 0x0A,
    EXPRESSION      = 0x0B,
    SUSTAIN         = 0x40,
    RESET_ALL_CTRLS = 0x79,
    ALL_NOTES_OFF   = 0x7B,
};

// The defaults: a channel's pitch bend (XMIDI.ASM), a sequence's volume in percent (YAMAHA.INC).
enum : uint8_t {
    DEF_PITCH_L   = 0x00,
    DEF_PITCH_H   = 0x40,   // Default pitch bend = 4000h (mid-way)
    DEF_SYNTH_VOL = 0x64,   // Init vol=100%
};

}  // namespace ail

#endif // V2_AIL_DRIVER_H
