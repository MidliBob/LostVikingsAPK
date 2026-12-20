// engine/words.h — a word of the 8086's memory, read and written one way.
//
// The engine's images — DS, FS, GS, a script's segment, a level's chunks — are the DOS program's bytes: a word lies
// low byte first and at any offset, the odd ones included. A dereferenced pointer cast, `*(uint16_t*)(s + off)`,
// reads such a word only by the compiler's leave: the access is unaligned, and of a type the bytes were not declared
// with. These helpers say the same through memcpy — the compiler makes it the same single move — and carry the
// signedness in the name:
//
//   ld16u(p)    ld16s(p)       the word at p, unsigned / signed                MOV ax, [p]
//   ld32u(p)    ld32s(p)       the double word at p
//   st16(p, v)  st32(p, v)     the store                                       MOV [p], ax
//
// Nothing else happens in them: no trap, no mirror of the state carrier, no wrap of the offset. A word addressed as
// the 8086 addresses it — by an offset within a segment's 64 KB image — has a second form, in which the offset of the
// high byte wraps from FFFF to 0000 where a host pointer would leave the image:
//
//   ld16u_wrap(image, off)     st16_wrap(image, off, v)
//
// What needs a trap or the mirror has its own vocabulary (V2VM::ds_read / ds_write, ObjMem and ObjRef, v2gs()).

#ifndef V2_ENGINE_WORDS_H
#define V2_ENGINE_WORDS_H

#include <cstdint>

// The pointer forms take the host's byte order for the 8086's, as the casts they replace did.
static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "the engine's images are little-endian, and so must the host be");

// Inlined in every build, the -O0 ones too, and stepped over by a debugger as one line of the caller.
#define V2_WORD_ACCESS [[gnu::always_inline, gnu::artificial]] inline

V2_WORD_ACCESS uint16_t ld16u(const void* p) { uint16_t v; __builtin_memcpy(&v, p, sizeof v); return v; }
V2_WORD_ACCESS int16_t  ld16s(const void* p) { int16_t v;  __builtin_memcpy(&v, p, sizeof v); return v; }
V2_WORD_ACCESS uint32_t ld32u(const void* p) { uint32_t v; __builtin_memcpy(&v, p, sizeof v); return v; }
V2_WORD_ACCESS int32_t  ld32s(const void* p) { int32_t v;  __builtin_memcpy(&v, p, sizeof v); return v; }
V2_WORD_ACCESS void st16(void* p, uint16_t v) { __builtin_memcpy(p, &v, sizeof v); }
V2_WORD_ACCESS void st32(void* p, uint32_t v) { __builtin_memcpy(p, &v, sizeof v); }

V2_WORD_ACCESS uint16_t ld16u_wrap(const uint8_t* image, uint16_t off) {
    return (uint16_t)(image[off] | (image[(uint16_t)(off + 1)] << 8));
}
V2_WORD_ACCESS void st16_wrap(uint8_t* image, uint16_t off, uint16_t v) {
    image[off] = (uint8_t)v; image[(uint16_t)(off + 1)] = (uint8_t)(v >> 8);
}

#undef V2_WORD_ACCESS

#endif
