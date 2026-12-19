// v2_native_opl.h — what v2_native_opl.cpp gives the other modules: the sound card the AIL driver plays on (one
// OPL3 behind the SBPro ports), the driver's timer ticks, and the mix into the audio device's buffer.
#pragma once
#include <cstdint>

// The SBPro port model — the interpreter's and the native driver's OUT / IN hooks (game thread): the register-index
// latches, the shadow register files, each data write queued for the mixer with its sample position.
extern "C" void v2_nopl_sbpro_out(uint16_t port, uint8_t val);
extern "C" uint8_t v2_nopl_sbpro_in(uint16_t port);
// (#83) The SINK port model (audio thread): the same translation, the write straight into the chip.
extern "C" void v2_nopl_sink_out(uint16_t port, uint8_t val);
extern "C" uint8_t v2_nopl_sink_in(uint16_t port);

// The legacy captures of the m2c runtime's OUT hook (asm.cpp): the AdLib ports 0x388 / 0x389 — an explicit no-op,
// the interpreted driver uses the SBPro ports — and the PIT divisor seg002's timer service programs, logged only.
extern "C" void v2_nopl_out(uint16_t port, uint8_t val);
extern "C" void v2_nopl_set_pit_divisor(uint32_t divisor);

// The clock: the device rate play.cpp obtained (its call also says the device is open), the driver's tick rate, the
// ticks pumped so far (the MIDI lane's clock).
extern "C" void v2_nopl_set_mix_rate(uint32_t rate);
extern "C" uint32_t v2_nopl_get_rate(void);
extern "C" void v2_nopl_set_tick_hz(double hz);
extern "C" double v2_nopl_get_tick_hz(void);
extern "C" uint64_t v2_nopl_ticks_done(void);
// The game thread's pump: the FRAME mode's ticks (the test / headless / lockstep worlds and a game build without an
// audio device — a pure function of the frame counter); in the game build's real-time mode the audio thread ticks.
extern "C" void v2_nopl_pump(void);
// The lockstep: the frame mode on every peer (the audio clock is not shared).
extern "C" void v2_nopl_force_frame_ticks(void);

// The audio thread's mix: the queued writes applied at their timestamps, the samples generated and ADDED into the
// caller's stereo buffer.
extern "C" void v2_nopl_mix(int16_t* stereo, uint32_t frames);

// The state image: the OPL register file the driver wrote (with the frame mode's tick accumulator), and its replay
// into the chip after a restore.
extern "C" uint8_t* v2_nopl_regs_data(uint32_t* size);
extern "C" void v2_nopl_regs_replay(void);
