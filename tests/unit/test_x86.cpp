// The 8086's instructions by name (src/sdl/engine/x86.h), each against a model of the instruction written out bit
// by bit, over every 16-bit value: the byte swap, the rotations through the carry, the rotation of a double word,
// the sign extension of a byte, the negation.
#include <cstdint>
#include "unit.h"
#include "engine/x86.h"

namespace {
// RCL v, 1 as the processor does it: the carry enters at bit 0, bit 15 leaves into the carry.
void rcl_step(uint16_t* v, unsigned* cf) {
    const unsigned out = (*v >> 15) & 1u;
    *v = (uint16_t)((*v << 1) | *cf);
    *cf = out;
}
// ROR eax, 1.
uint32_t ror_step(uint32_t v) { return (v >> 1) | ((v & 1u) << 31); }
}

static_assert(xchg_bytes(0x12AB) == 0xAB12, "XCHG ah, al");
static_assert(rcr1(0x0001, 1) == 0x8000, "RCR: the carry enters at bit 15, bit 0 leaves");
static_assert(rcl(0x8001, 1, 0) == 0x0002, "RCL: the carry enters at bit 0, bit 15 leaves");
static_assert(rcl(0x8001, 2, 0) == 0x0005, "RCL by two: what left first comes back at bit 0");
static_assert(ror32(0x12345678u, 16) == 0x56781234u, "ROR eax, 16 swaps the halves");
static_assert(sext8(0x80) == -128 && sext8(0x7F) == 127, "CBW");
static_assert(neg16(1) == 0xFFFF && neg16(0x8000) == 0x8000 && neg16(0) == 0, "NEG");

UNIT_TEST(x86_xchg_bytes_swaps_the_two_bytes) {
    int wrong = 0;
    for (uint32_t v = 0; v < 0x10000; v++) {
        const uint16_t r = xchg_bytes((uint16_t)v);
        if ((r >> 8) != (v & 0xFF) || (r & 0xFF) != (v >> 8)) wrong++;
        if (xchg_bytes(r) != v) wrong++;
    }
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(x86_rcr1_shifts_right_with_the_carry_at_bit_15) {
    int wrong = 0;
    for (uint32_t v = 0; v < 0x10000; v++) for (unsigned cf = 0; cf < 2; cf++) {
        const uint16_t r = rcr1((uint16_t)v, cf);
        if ((unsigned)(r >> 15) != cf || (r & 0x7FFF) != (v >> 1)) wrong++;
    }
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(x86_rcl_is_that_many_single_steps_through_the_carry) {
    int wrong = 0;
    for (uint32_t v = 0; v < 0x10000; v++) for (unsigned cf = 0; cf < 2; cf++) {
        uint16_t m = (uint16_t)v; unsigned c = cf;
        for (unsigned n = 1; n <= 16; n++) {
            rcl_step(&m, &c);
            if (rcl((uint16_t)v, n, cf) != m) wrong++;
        }
    }
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(x86_rcl_by_three_with_the_carry_clear_is_the_17_bit_rotation) {
    // the form the replicas of the random generator's second path spelled out
    int wrong = 0;
    for (uint32_t v = 0; v < 0x10000; v++) {
        uint32_t v17 = v;
        v17 = ((v17 << 3) | (v17 >> 14)) & 0x1FFFF;
        if (rcl((uint16_t)v, 3, 0) != (uint16_t)(v17 & 0xFFFF)) wrong++;
    }
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(x86_ror32_is_that_many_single_steps) {
    const uint32_t samples[] = { 0u, 1u, 0x80000000u, 0x12345678u, 0xFFFFFFFFu, 0xDEADBEEFu, 0x00010000u, 0x0000FFFFu };
    int wrong = 0;
    for (uint32_t s : samples) {
        uint32_t m = s;
        for (unsigned n = 1; n <= 31; n++) {
            m = ror_step(m);
            if (ror32(s, n) != m) wrong++;
        }
        if (ror32(s, 16) != ((s >> 16) | (s << 16))) wrong++;
    }
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(x86_sext8_copies_bit_7_into_the_high_byte) {
    int wrong = 0;
    for (unsigned b = 0; b < 0x100; b++) {
        const uint16_t ax = (uint16_t)sext8((uint8_t)b);
        if ((ax & 0xFF) != b || (ax >> 8) != ((b & 0x80) ? 0xFFu : 0x00u)) wrong++;
        if (sext8((int8_t)b) != (int16_t)(int8_t)b) wrong++;         // a signed byte passes by its bits
    }
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(x86_neg16_is_the_two_s_complement_and_leaves_8000h) {
    int wrong = 0;
    for (uint32_t v = 0; v < 0x10000; v++) {
        const uint16_t r = neg16((uint16_t)v);
        if ((uint16_t)(r + v) != 0) wrong++;
        if (r != (uint16_t)(~v + 1u)) wrong++;
    }
    CHECK_EQ(wrong, 0);
    CHECK_EQ(neg16(0x8000), 0x8000);
    CHECK_EQ((int16_t)neg16((uint16_t)(int16_t)-5), 5);
}
