// A word of the 8086's memory (src/sdl/engine/words.h): two bytes, the low one first, at any address; read with
// the signedness the helper's name says; in the wrap form the high byte lies at the offset + 1 modulo 64 KB.
#include <cstdint>
#include <cstring>
#include "unit.h"
#include "engine/words.h"

namespace {
// A buffer of guard bytes with the word's place at an odd address or an even one.
struct Field {
    alignas(8) uint8_t bytes[16];
    Field() { memset(bytes, 0xCC, sizeof bytes); }
    bool guards_whole(int at, int size) const {
        for (int i = 0; i < (int)sizeof bytes; i++) if ((i < at || i >= at + size) && bytes[i] != 0xCC) return false;
        return true;
    }
};
}

UNIT_TEST(words_every_value_reads_as_its_two_bytes) {
    int wrong = 0;
    for (uint32_t v = 0; v < 0x10000; v++) for (int at = 3; at <= 4; at++) {
        Field f; f.bytes[at] = (uint8_t)v; f.bytes[at + 1] = (uint8_t)(v >> 8);
        if (ld16u(f.bytes + at) != (uint16_t)v) wrong++;
        if (ld16s(f.bytes + at) != (int16_t)(uint16_t)v) wrong++;
    }
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(words_the_signed_read_turns_negative_at_8000h) {
    const uint8_t b[4] = { 0xFF, 0x7F, 0x00, 0x80 };
    CHECK_EQ(ld16s(b), 32767);
    CHECK_EQ(ld16s(b + 2), -32768);
    CHECK_EQ(ld16u(b + 2), 0x8000);
    CHECK_EQ(ld16s(b + 1), 0x007F);          // the bytes 7F 00, across the two words
}

UNIT_TEST(words_a_store_writes_two_bytes_low_first_and_no_other) {
    int wrong = 0;
    for (uint32_t v = 0; v < 0x10000; v++) for (int at = 3; at <= 4; at++) {
        Field f; st16(f.bytes + at, (uint16_t)v);
        if (f.bytes[at] != (uint8_t)v || f.bytes[at + 1] != (uint8_t)(v >> 8) || !f.guards_whole(at, 2)) wrong++;
    }
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(words_a_store_takes_a_signed_value_by_its_bits) {
    Field f; st16(f.bytes + 5, (int16_t)-2);
    CHECK_EQ(f.bytes[5], 0xFE); CHECK_EQ(f.bytes[6], 0xFF);
    CHECK_EQ(ld16s(f.bytes + 5), -2);
}

UNIT_TEST(words_double_words) {
    for (int at = 3; at <= 4; at++) {
        Field f; st32(f.bytes + at, 0x89ABCDEFu);
        CHECK_EQ(f.bytes[at], 0xEF); CHECK_EQ(f.bytes[at + 1], 0xCD); CHECK_EQ(f.bytes[at + 2], 0xAB); CHECK_EQ(f.bytes[at + 3], 0x89);
        CHECK(f.guards_whole(at, 4));
        CHECK_EQ(ld32u(f.bytes + at), 0x89ABCDEFu);
        CHECK_EQ(ld32s(f.bytes + at), (int32_t)0x89ABCDEFu);
        CHECK(ld32s(f.bytes + at) < 0);
        CHECK_EQ(ld16u(f.bytes + at), 0xCDEF); CHECK_EQ(ld16u(f.bytes + at + 2), 0x89AB);   // the low word first
    }
}

UNIT_TEST(words_the_wrap_form_reads_as_the_pointer_form_below_the_last_offset) {
    static uint8_t image[0x10000];
    for (uint32_t i = 0; i < sizeof image; i++) image[i] = (uint8_t)(i * 7 + (i >> 8));
    int wrong = 0;
    for (uint32_t off = 0; off < 0xFFFF; off++) if (ld16u_wrap(image, (uint16_t)off) != ld16u(image + off)) wrong++;
    CHECK_EQ(wrong, 0);
}

UNIT_TEST(words_the_wrap_form_takes_the_high_byte_from_offset_zero_after_ffff) {
    static uint8_t image[0x10000];
    memset(image, 0xCC, sizeof image);
    image[0xFFFF] = 0x34; image[0x0000] = 0x12;
    CHECK_EQ(ld16u_wrap(image, 0xFFFF), 0x1234);
    st16_wrap(image, 0xFFFF, 0xBEEF);
    CHECK_EQ(image[0xFFFF], 0xEF); CHECK_EQ(image[0x0000], 0xBE);
    CHECK_EQ(image[0x0001], 0xCC); CHECK_EQ(image[0xFFFE], 0xCC);
    st16_wrap(image, 0x1001, 0x0102);
    CHECK_EQ(image[0x1001], 0x02); CHECK_EQ(image[0x1002], 0x01);
    CHECK_EQ(image[0x1000], 0xCC); CHECK_EQ(image[0x1003], 0xCC);
}
