// v2_ail_interp.h — what v2_ail_interp.cpp gives the other modules: the interpreter that runs the AIL driver
// blobs (SBPFM.ADV, MT32MPU.ADV) instruction by instruction, and its instances.
#pragma once
#include <cstdint>
#include <cstdio>

// ---------------------------------------------------------------------------------------------------------------------
// The verify pair: instance 0 drives the shadow world, instance 1 the real (m2c) world. Every entry point acts on
// the SELECTED instance; v2_ail.cpp selects per call.
// ---------------------------------------------------------------------------------------------------------------------
void v2_ail_interp_use(int idx);
int v2_ail_interp_current(void);   // 0 = shadow, 1 = real
// The driver's CLI-model lock (recursive; every fn entry holds it): the DOS original ran the whole AIL API under
// PUSHF/CLI against the INT8 tick. Whoever copies the driver's state or ticks it from another thread takes it too.
void* v2_ail_interp_lock();
void v2_ail_interp_unlock();

void v2_ail_interp_load(const uint8_t* blob, uint32_t blob_size, const uint8_t* bank, uint32_t bank_size);
void v2_ail_interp_map_segment(uint16_t para, uint8_t* ptr, uint32_t size);
struct V2StateView;
void v2_ail_interp_map_state(uint16_t para, const V2StateView& st);   // the game's DS at its paragraph: the state itself (64 KB), its bytes through the state's accessors
// Run the blob at its REAL paragraph (flat-arena resolve for code and intra-blob data); the real instance only
void v2_ail_interp_set_code_para(uint16_t para);
void v2_ail_interp_set_io(void (*out_fn)(uint16_t, uint8_t), uint8_t (*in_fn)(uint16_t));
void v2_ail_interp_set_callback(uint16_t (*cb)());
void v2_ail_interp_set_midi_tap(void (*fn)(uint16_t, uint16_t, uint16_t));   // UX stage 11: the current instance

// A function code's handler in the blob's own fn table (0 = absent), a call of a handler with the sub_1bec2 stack
// shape (args[0] = the driver id), the same by function code; dx of the last call (far values return in dx:ax).
uint16_t v2_ail_fn_lookup(uint16_t fn_code);
uint16_t v2_ail_interp_call(uint16_t fn_off, const uint16_t* args, int argc);
uint16_t v2_ail_call_fn_code(uint16_t fn_code, const uint16_t* args, int argc);
uint16_t v2_ail_interp_last_dx();
uint16_t v2_ail_interp_peek(uint16_t off);   // a word inside the working blob (diagnostics / verify)

// Stage 6.1 w3, the unit-check surface for the native sequencer port: the current instance's blob image (code +
// live data), the shadow instance's fake blob paragraph, swappable IO hooks for the judge's OUT capture.
uint8_t* v2_ail_interp_data_raw(uint32_t* size_out);
uint16_t v2_ail_interp_drv_para();
void v2_ail_interp_set_io_hooks(void (*o)(uint16_t, uint8_t), uint8_t (*i)(uint16_t));
void v2_ail_interp_get_io_hooks(void (**o)(uint16_t, uint8_t), uint8_t (**i)(uint16_t));

// The FULL window trace (stage 6.1 w3): armed per fn67 tick from v2_ail.cpp — every step logs ip, 4 opcode bytes
// and the registers into the file.
extern int v2_ail_pctrace_full_on;
extern FILE* v2_ail_pctrace_full_f;

// ---------------------------------------------------------------------------------------------------------------------
// The SINK instance — the audible "speaker" of the test build: a third, verification-free instance that
// mirrors every bridged real call and ticks in the audio callback by the sample clock.
// ---------------------------------------------------------------------------------------------------------------------
void v2_ail_sinki_load(const uint8_t* blob, uint32_t bs, const uint8_t* bank, uint32_t ks);
void v2_ail_sinki_map(uint16_t para, uint8_t* ptr, uint32_t size);         // append: the flat DOS arena
void v2_ail_sinki_map_front(uint16_t para, uint8_t* ptr, uint32_t size);   // prepend: a narrow private window that must shadow it
void v2_ail_sinki_set_io(void (*out_fn)(uint16_t, uint8_t), uint8_t (*in_fn)(uint16_t));
void v2_ail_sinki_set_callback(uint16_t (*cb)());
void v2_ail_sinki_set_midi_tap(void (*fn)(uint16_t, uint16_t, uint16_t));   // UX stage 11
uint16_t v2_ail_sinki_call(uint16_t fn_off, const uint16_t* args, int argc);
uint16_t v2_ail_sinki_fn_lookup(uint16_t fn_code);

// ---------------------------------------------------------------------------------------------------------------------
// UX stage 11 (SOUND < MT32 >, v2_mt32.cpp): the instance running the game's own Roland MT-32 driver on the audio
// thread. Same shape as the sink.
// ---------------------------------------------------------------------------------------------------------------------
void     v2_ail_mt32i_load(const uint8_t* blob, uint32_t bs, const uint8_t* bank, uint32_t ks);
void     v2_ail_mt32i_map(uint16_t para, uint8_t* ptr, uint32_t size);
void     v2_ail_mt32i_map_front(uint16_t para, uint8_t* ptr, uint32_t size);
void     v2_ail_mt32i_set_io(void (*out_fn)(uint16_t, uint8_t), uint8_t (*in_fn)(uint16_t));
void     v2_ail_mt32i_set_callback(uint16_t (*cb)());
uint16_t v2_ail_mt32i_call(uint16_t fn_off, const uint16_t* args, int argc);
uint16_t v2_ail_mt32i_last_dx(void);
uint16_t v2_ail_mt32i_peek(uint16_t off);
uint16_t v2_ail_mt32i_fn_lookup(uint16_t fn_code);
