// The archive's LZSS stream decompressed between buffers (src/sdl/engine/resources.h v2_lzss_decompress — the
// private reads' decompressor; the game's own reader works on the game's memory and is the function tests'):
// a flag byte, low bit first, then eight items — a set bit is a literal byte, a clear one a two-byte reference:
// twelve bits of ring offset, four of length - 3. The ring is 4096 zero bytes at the start and is written from
// offset 0. The size the stream is asked for is the archive's own word: the count of bytes less one. The stream
// has a length and the destination a room: a stream that ends before the size is reached, or a room smaller than
// the size, gives 0.
#include <cstdint>
#include <cstring>
#include "unit.h"
#include "engine/resources.h"

namespace {
// A stream decompressed for `size_less_one + 1` bytes into a buffer with guards on both sides; `room` bytes of
// it are the destination's.
struct Out { uint8_t bytes[64]; uint32_t n; bool guards_whole; };
Out unpack(std::initializer_list<int> stream, uint16_t size_less_one, uint32_t room = 64) {
    uint8_t src[64]; memset(src, 0xEE, sizeof src);
    size_t i = 0; for (int b : stream) src[i++] = (uint8_t)b;
    uint8_t buf[8 + 64 + 8]; memset(buf, 0xCC, sizeof buf);
    Out o; o.n = v2_lzss_decompress(src, (uint32_t)i, buf + 8, room, size_less_one);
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

UNIT_TEST(lzss_the_ring_wraps_at_its_end) {
    // two literals at ring 0 and 1, then four bytes from offset FFFh: the ring's last byte — a zero — and the
    // bytes from offset 0 on, among them the zero the reference itself has just written at ring 2
    const Out o = unpack({0x03, 'h', 'i', 0xFF, 0x1F}, 5);
    CHECK_EQ(o.n, 6u);
    CHECK(o.bytes[0] == 'h' && o.bytes[1] == 'i' && o.bytes[2] == 0 && o.bytes[3] == 'h' && o.bytes[4] == 'i' && o.bytes[5] == 0);
    CHECK(o.guards_whole);
}

UNIT_TEST(lzss_a_stream_that_ends_early_gives_nothing) {
    CHECK_EQ(unpack({0xFF, 'a', 'b', 'c'}, 7).n, 0u);            // eight literals asked for, three there
    CHECK_EQ(unpack({0x01, 'a'}, 1).n, 0u);                       // the second item has no bytes
    CHECK_EQ(unpack({0x00, 0x00}, 2).n, 0u);                      // half a reference
    CHECK_EQ(unpack({}, 0).n, 0u);                                // no flag byte
    CHECK_EQ(unpack({0xFF, 'a', 'b', 'c'}, 2).n, 3u);            // ... and the same stream asked for what it has
}

UNIT_TEST(lzss_a_room_too_small_is_not_written) {
    const Out o = unpack({0xFF, 'V', 'I', 'K', 'I', 'N', 'G', 'S', '!'}, 7, 7);   // eight bytes, room for seven
    CHECK_EQ(o.n, 0u);
    CHECK(o.guards_whole);                                         // (n = 0: every byte of the buffer is a guard)
    CHECK_EQ(unpack({0xFF, 'V', 'I', 'K', 'I', 'N', 'G', 'S', '!'}, 7, 8).n, 8u);
}

UNIT_TEST(lzss_the_largest_chunk_is_64k) {
    // a size word of FFFFh is 10000h bytes: 3 literals, then references of 18 bytes at offset 0 — the ring's
    // first bytes over and over
    static uint8_t src[8192], dest[0x10000 + 16];             // 481 flag bytes of eight references: 69 357 bytes of output
    uint32_t n = 0;
    src[n++] = 0x07; src[n++] = 'a'; src[n++] = 'b'; src[n++] = 'c';
    for (int k = 0; k < 5; k++) { src[n++] = 0x00; src[n++] = 0xF0; }          // the rest of the first flag byte: five references
    while (n + 17 <= sizeof src) { src[n++] = 0x00; for (int k = 0; k < 8; k++) { src[n++] = 0x00; src[n++] = 0xF0; } }
    memset(dest, 0xCC, sizeof dest);
    const uint32_t got = v2_lzss_decompress(src, n, dest, 0x10000, 0xFFFF);
    CHECK_EQ(got, 0x10000u);
    CHECK(dest[0] == 'a' && dest[1] == 'b' && dest[2] == 'c' && dest[3] == 'a' && dest[0xFFFF] != 0xCC);
    CHECK_EQ(dest[0x10000], (uint8_t)0xCC);
    CHECK_EQ(v2_lzss_decompress(src, n, dest, 0xFFFF, 0xFFFF), 0u);            // one byte of room less: nothing
}
