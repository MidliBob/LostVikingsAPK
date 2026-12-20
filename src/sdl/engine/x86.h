// engine/x86.h — the 8086's instructions that C++ has no operator for, by name.
//
// A replica follows its original instruction by instruction. Where the original swaps the halves of a register,
// rotates through the carry or negates in place, C++ has only shifts, masks and casts to say it with; each such
// spelling stands here once, under the instruction's name, and a replica's line reads as the line of the listing
// it mirrors:
//
//   xchg_bytes(ax)       XCHG ah, al
//   rcr1(v, cf)          RCR v, 1        the carry enters at bit 15
//   rcl(v, n, cf)        RCL v, n        n steps of the 17 bits {CF, v} to the left; the 16 bits of v after them
//   ror32(eax, n)        ROR eax, n
//   sext8(al)            CBW             the same word SAR ax, 8 leaves of a byte in ah
//   neg16(ax)            NEG ax          8000h stays 8000h
//
// They compute a value and touch no flag: where the original goes on to use the carry an instruction leaves, the
// replica says so itself.

#ifndef V2_ENGINE_X86_H
#define V2_ENGINE_X86_H

#include <cstdint>

constexpr uint16_t xchg_bytes(uint16_t ax) { return (uint16_t)((ax >> 8) | (ax << 8)); }

constexpr uint16_t rcr1(uint16_t v, unsigned cf) { return (uint16_t)((v >> 1) | ((cf & 1u) << 15)); }

// n = 1..16
constexpr uint16_t rcl(uint16_t v, unsigned n, unsigned cf) {
    const uint32_t v17 = ((uint32_t)(cf & 1u) << 16) | v;
    return (uint16_t)((v17 << n) | (v17 >> (17 - n)));
}

// n = 1..31
constexpr uint32_t ror32(uint32_t eax, unsigned n) { return (eax >> n) | (eax << (32 - n)); }

constexpr int16_t sext8(uint8_t al) { return (int16_t)(int8_t)al; }

constexpr uint16_t neg16(uint16_t ax) { return (uint16_t)(0u - ax); }

#endif
