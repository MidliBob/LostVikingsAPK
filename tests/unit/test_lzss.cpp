// The archive's LZSS decompressor (src/sdl/engine/resources.h): a flag byte, low bit first, then eight items — a
// set bit is a literal byte, a clear one a two-byte reference: twelve bits of ring offset, four of length - 3.
// The ring is 4096 zero bytes at the start and is written from offset 0. The size the stream is asked for is the
// archive's own word: the count of bytes less one.
#include <cstdint>
#include <cstring>
#include "unit.h"
#include "engine/resources.h"

namespace {
// A stream decompressed for `size_less_one + 1` bytes into a buffer with guards on both sides.
struct Out { uint8_t bytes[64]; uint32_t n; bool guards_whole; };
Out unpack(std::initializer_list<int> stream, uint16_t size_less_one, uint8_t* ring = nullptr) {
    uint8_t src[64]; memset(src, 0xEE, sizeof src);
    size_t i = 0; for (int b : stream) src[i++] = (uint8_t)b;
    uint8_t buf[8 + 64 + 8]; memset(buf, 0xCC, sizeof buf);
    Out o; o.n = v2_lzss_decompress(src, buf + 8, size_less_one, ring);
    memcpy(o.bytes, buf + 8, sizeof o.bytes);
    o.guards_whole = true;
    for (int k = 0; k < 8; k++) if (buf[k] != 0xCC) o.guards_whole = false;
    for (uint32_t k = 8 + o.n; k < sizeof buf; k++) if (buf[k] != 0xCC) o.guards_whole = false;
    return o;
}
}

UNIT_TEST(lzss_literals) {
    const Out o = unpack({0xFF, 'V', 'I', 'K', 'I', 'N', 'G', 'S', '!'}, 7);
    CHECK_EQ(o.n, 8u);
    CHECK(memcmp(o.bytes, "VIKINGS!", 8) == 0);
    CHECK(o.guards_whole);
}

UNIT_TEST(lzss_one_byte_is_the_least) {
    const Out o = unpack({0x01, 'x'}, 0);         // size word 0: one byte
    CHECK_EQ(o.n, 1u);
    CHECK_EQ(o.bytes[0], (uint8_t)'x');
    CHECK(o.guards_whole);
}

UNIT_TEST(lzss_a_reference_into_the_untouched_ring_is_zeros) {
    const Out o = unpack({0x00, 0x00, 0x10}, 3);  // offset 0x000, length 1 + 3
    CHECK_EQ(o.n, 4u);
    CHECK(o.bytes[0] == 0 && o.bytes[1] == 0 && o.bytes[2] == 0 && o.bytes[3] == 0);
    CHECK(o.guards_whole);
}

UNIT_TEST(lzss_a_reference_to_what_was_just_written) {
    // three literals at ring 0..2, then a reference to them: offset 0, length 3
    const Out o = unpack({0x07, 'A', 'B', 'C', 0x00, 0x00}, 5);
    CHECK_EQ(o.n, 6u);
    CHECK(memcmp(o.bytes, "ABCABC", 6) == 0);
}

UNIT_TEST(lzss_a_reference_that_overlaps_its_own_output_repeats) {
    // one literal at ring 0, then offset 0, length 5: each byte read is the one just written
    const Out o = unpack({0x01, 'A', 0x00, 0x20}, 5);
    CHECK_EQ(o.n, 6u);
    CHECK(memcmp(o.bytes, "AAAAAA", 6) == 0);
}

UNIT_TEST(lzss_the_size_ends_a_reference_in_its_middle) {
    const Out o = unpack({0x01, 'Z', 0x00, 0xF0}, 3);   // the reference would give 18 bytes; 3 are left
    CHECK_EQ(o.n, 4u);
    CHECK(memcmp(o.bytes, "ZZZZ", 4) == 0);
    CHECK(o.guards_whole);
}

UNIT_TEST(lzss_a_second_flag_byte_after_eight_items) {
    const Out o = unpack({0xFF, '0', '1', '2', '3', '4', '5', '6', '7', 0x03, '8', '9'}, 9);
    CHECK_EQ(o.n, 10u);
    CHECK(memcmp(o.bytes, "0123456789", 10) == 0);
}

UNIT_TEST(lzss_the_ring_as_the_stream_left_it) {
    uint8_t ring[4096]; memset(ring, 0x55, sizeof ring);
    const Out o = unpack({0x03, 'h', 'i', 0x00, 0x00}, 4, ring);   // "hi", then three bytes from offset 0: 'h', 'i' and the 'h' just written
    CHECK_EQ(o.n, 5u);
    CHECK(memcmp(o.bytes, "hihih", 5) == 0);
    CHECK(memcmp(ring, "hihih", 5) == 0);                          // what was written, in order, from offset 0
    bool rest_zero = true; for (int k = 5; k < 4096; k++) if (ring[k]) rest_zero = false;
    CHECK(rest_zero);
}
