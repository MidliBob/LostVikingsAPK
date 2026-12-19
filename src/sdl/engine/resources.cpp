// resources.cpp — the archive: DATA.DAT chunks and the LZSS decompressor.
#include <cstdint>
#include <cstring>
#include <cstdio>
#ifndef _WIN32
#include <unistd.h>    // _exit, close, syscall — some libcs pull these in transitively, Ubuntu's does not.
#endif
#include <cerrno>
#include <dirent.h>    // the archive's case-insensitive lookup (v2_open_data_dat; mingw-w64 has it too)
#include <strings.h>   // strcasecmp
#include <SDL2/SDL.h>
#include "engine/resources.h"
#include "app/parallax.h"
#include "debug/probes.h"
#include "engine/fntest.h"
#include "engine/memory.h"
#include "engine/startup.h"
#include "v2_assets.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "v2_render_funcs.h"

// ============================================================================
// V2 Resource System — LZSS decompressor + DATA.DAT reader
// Exact replica of sub_10982 (read_chunk). Writes to shadow buffers.
// ============================================================================
FILE* v2_data_handle = nullptr; // v2's own DATA.DAT handle

// LZSS decompress from compressed data into destination buffer.
// Exact replica of sub_10982 decompression loop.
// src = compressed data, dest = output buffer, decompressed_size = target size.
// Returns number of bytes written.
// ring_out: if non-null, receives the final ring buffer state (LZSS sliding window).
// In the original, this is FS[0..0xFFF] — written by the decompressor during operation.
static bool v2_lzss_trace = false; // set before call to enable tracing
uint32_t v2_lzss_decompress(const uint8_t* src, uint8_t* dest, uint16_t decompressed_size,
                                    uint8_t* ring_out /* = nullptr */) {
    uint8_t ring[4096]; // 4KB ring buffer (ds:0..0xFFF in original)
    memset(ring, 0, 4096);
    uint16_t bx = 0;   // ring buffer write pos
    uint16_t si = 0;    // source read pos
    uint16_t di = 0;    // dest write pos
    uint16_t dx = decompressed_size;
    int _trace_n = 0;
    if (v2_lzss_trace) fprintf(stderr, "LZSS-TRACE: START decomp_size=%d src[0..3]=%02X%02X%02X%02X\n", decompressed_size, src[0], src[1], src[2], src[3]);

    auto finish = [&]() {
        if (ring_out) memcpy(ring_out, ring, 4096);
        return di;
    };

    while (true) {
        uint8_t flags = src[si++];
        for (int bit = 0; bit < 8; bit++) {
            if (flags & 1) {
                // Literal byte
                uint8_t val = src[si++];
                if (v2_lzss_trace && _trace_n < 30) { _trace_n++; fprintf(stderr, "LZSS[%d]: LIT si=%04X val=%02X → di=%04X bx=%04X\n", _trace_n, si-1, val, di, bx); }
                ring[bx] = val;
                bx = (bx + 1) & 0xFFF;
                dest[di++] = val;
                dx--;
                if (dx >= decompressed_size) return finish();
            } else {
                // Back-reference: 2 bytes → offset (12 bits) + length (4 bits) + 3
                uint16_t ref = *(uint16_t*)(src + si);
                si += 2;
                uint16_t length = ((ref >> 12) & 0xF) + 3;
                uint16_t offset = ref & 0xFFF;
                if (v2_lzss_trace && _trace_n < 30) { _trace_n++; fprintf(stderr, "LZSS[%d]: REF si=%04X ref=%04X off=%03X len=%d → di=%04X bx=%04X ring[off]=%02X\n", _trace_n, si-2, ref, offset, length, di, bx, ring[offset]); }
                for (uint16_t j = 0; j < length; j++) {
                    uint8_t val = ring[offset];
                    ring[bx] = val;
                    bx = (bx + 1) & 0xFFF;
                    dest[di++] = val;
                    dx--;
                    if (dx >= decompressed_size) return finish();
                    offset = (offset + 1) & 0xFFF;
                }
            }
            flags >>= 1;
        }
    }
    return finish();
}

// v2_read_chunk: read chunk from DATA.DAT into buffer.
// Exact replica of sub_10982/read_chunk: seek, read compressed, LZSS decompress.
// chunk_id = chunk number, dest = destination buffer, max_size = buffer size.
// Returns decompressed size, or 0 on failure.
// ds_ctx: the DS image receiving the orig side effects (header at 0x2BB4,
// plane size at 0x2BBC — orig sub_10982 freads them straight into DS).
// Defaults to the live shadow; isolated units pass their test image.

static uint32_t v2_read_chunk_archive(uint16_t chunk_id, uint8_t* dest, uint32_t max_size,
                                      uint8_t* ds_ctx = nullptr);
uint32_t v2_read_chunk(uint16_t chunk_id, uint8_t* dest, uint32_t max_size,
                              uint8_t* ds_ctx /* = nullptr */) {
    uint8_t* dctx = ds_ctx ? ds_ctx : v2_vm_shadow_ds;
    if (chunk_id == 0xFFFA) return 0; // special: no-op
    // (the archive handle opens inside v2_read_chunk_archive — the asset
    // path below must work with DATA.DAT absent entirely)

    // Stage 5.2: open-asset path (V2_ASSETS_DIR). Reproduces every DS side
    // effect of the archive loader: the 8B table header @2BB4, the u16
    // decomp size @2BBC, the FS ring image of the LZSS output window, and
    // the payload itself (round-trip-judged equal to the DATA.DAT stream).
    {
        if (v2_assets_on()) {
            // The record carries the chunk's COMP BLOCK exactly as the
            // archive stores it — run the SAME decompression path over it
            // (header mirror, FS+0x1000 comp copy, ring scratch, LZSS),
            // so every side effect matches the archive loader by
            // construction. Record layout: [8B header][comp block].
            static uint8_t rec[0x10000 + 16];
            uint8_t hdr8[8]; uint16_t first2 = 0;
            uint32_t clen = v2_assets_read(chunk_id, hdr8, &first2,
                                           rec, sizeof(rec));
            if (clen >= 2) {
                memcpy(dctx + DS_CHUNK_HDR, hdr8, 8);
                v2_gs_evac_mirror_span(dctx, DS_CHUNK_HDR, 8);
                uint16_t decompressed_size = first2;   // u16 lead of the block
                v2gs(dctx).decomp_size(decompressed_size);
                // fs_read_size = low 16 bits of (comp_size incl. the u16),
                // mirrors the archive's CX read into FS:0x1000.
                uint32_t comp_size = clen;   // rec = [u16][stream]
                uint32_t fs_read_size = (uint16_t)comp_size;
                uint32_t avail = (clen >= 2) ? clen - 2 : 0;
                uint32_t copy = fs_read_size < avail ? fs_read_size : avail;
                // The archive's invariant: the block lands in FS:0x1000 of a 64 KB
                // segment, so no record of DATA.DAT holds more than 0xF000 bytes of
                // stream. A packed asset that does (the 0xD800 SNES sound parts came
                // out as 0xF302, 2026-09-06) would overrun the shadow — refuse it loudly
                // instead of corrupting what follows v2_vm_shadow_fs.
                if (copy > V2_FS_SHADOW_SIZE - 0x1000) {
                    fprintf(stderr, "FATAL: chunk %04X: compressed block of %u bytes exceeds the archive's "
                            "FS window (0x%X) — repack it in smaller parts\n", chunk_id, copy,
                            (unsigned)(V2_FS_SHADOW_SIZE - 0x1000));
                    _exit(1);
                }
                memcpy(v2_vm_shadow_fs + 0x1000, rec + 2, copy);
                memset(v2_vm_shadow_fs, 0, 0x1000);
                static uint8_t comp_buf2[0x10000];
                memcpy(comp_buf2, v2_vm_shadow_fs + 0x1000, copy);
                uint32_t result = v2_lzss_decompress(comp_buf2, dest,
                                                     decompressed_size,
                                                     v2_vm_shadow_fs);
                v2_chunk_trace_note('C', chunk_id, dest, result,
                                    __builtin_return_address(0));
                if (v2_gs_evac_canonical && dest >= v2_gs_evac_canonical
                    && dest < v2_gs_evac_canonical + 0x10000)
                    v2_gs_evac_mirror_span(v2_gs_evac_canonical,
                                           (uint32_t)(dest - v2_gs_evac_canonical), result);
                return result;
            }
            // fall through to DATA.DAT on a miss (loud note already printed)
        }
    }
    return v2_read_chunk_archive(chunk_id, dest, max_size, ds_ctx);
}
// The archive's open — sub_12989's INT 21h/3Dh of "DATA.DAT" (the name at DS:86A3), and the lazy
// opens of the loaders below for the paths that run without the startup (the fn-test's units, the
// private reads). DOS matched a file name without regard to case, so where the file system is
// case-sensitive the exact name is tried first and then the directory's entries that equal it
// case-insensitively (a copy named data.dat is the same file to the original); the current
// directory first — the original's "current directory", the one its message names — then the
// directory of the executable (README: next to the vikings binary; the console content pack is
// looked up the same way). NULL with errno of the exact name's failure in the current directory
// when no attempt succeeded (the DOS code of the fatal message comes from it).
FILE* v2_open_data_dat(void) {
    FILE* f = nullptr;
    int err = ENOENT;
    char* base = SDL_GetBasePath();                     // ends with the path separator, or NULL
    const char* dirs[2] = { "", base };
    for (int i = 0; i < 2 && !f; i++) {
        if (!dirs[i]) continue;
        char path[4096];
        snprintf(path, sizeof path, "%sDATA.DAT", dirs[i]);
        f = fopen(path, "rb");
        if (f) break;
        if (i == 0) err = errno;
        if (errno != ENOENT) continue;                  // it is there and cannot be opened: no other spelling is meant
        DIR* d = opendir(dirs[i][0] ? dirs[i] : ".");
        if (!d) continue;
        for (struct dirent* e; !f && (e = readdir(d)) != nullptr; ) {
            if (strcasecmp(e->d_name, "DATA.DAT") != 0 || strcmp(e->d_name, "DATA.DAT") == 0) continue;
            snprintf(path, sizeof path, "%s%s", dirs[i], e->d_name);
            f = fopen(path, "rb");
        }
        closedir(d);
    }
    if (base) SDL_free(base);
    if (!f) errno = err;
    return f;
}

// UX stage 11: the MT-32 world (v2_mt32.cpp) reads its chunks — the MT-32 driver, bank, SFX set,
// the tracks' MT-32 variants — through the same private path: no DS / FS effects on the game.
uint32_t v2_chunk_read_private(uint16_t cid, uint8_t* dest, uint32_t max_size) {
    uint32_t len = 0;
    if (v2_assets_on()) return v2_parallax_read_private(cid, dest, max_size, &len) ? len : 0;
    // the archive, privately: table entry -> [u16 size-1][LZSS stream], decompressed here (no header
    // mirror, no FS ring — the loader's DS effects belong to the game's own chunk loads only)
    static FILE* f = nullptr;
    if (!f) { f = v2_open_data_dat(); if (!f) return 0; }
    uint8_t header[8];
    if (fseek(f, (long)cid * 4, SEEK_SET) || fread(header, 8, 1, f) != 1) return 0;
    const uint32_t off = (uint32_t)(header[0] | (header[1] << 8) | (header[2] << 16) | ((uint32_t)header[3] << 24));
    const uint32_t nxt = (uint32_t)(header[4] | (header[5] << 8) | (header[6] << 16) | ((uint32_t)header[7] << 24));
    if (nxt <= off + 2 || nxt - off > 0x10000) return 0;
    static uint8_t comp[0x10000 + 16];
    uint8_t sz[2];
    if (fseek(f, (long)off, SEEK_SET) || fread(sz, 2, 1, f) != 1) return 0;
    const uint16_t dsize = (uint16_t)(sz[0] | (sz[1] << 8));
    if ((uint32_t)dsize + 1 > max_size) return 0;
    const uint32_t clen = nxt - off - 2;
    if (fread(comp, 1, clen, f) != clen) return 0;
    len = v2_lzss_decompress(comp, dest, dsize, nullptr);
    return len == (uint32_t)dsize + 1 ? len : 0;
}

static uint32_t v2_read_chunk_archive(uint16_t chunk_id, uint8_t* dest, uint32_t max_size,
                                      uint8_t* ds_ctx) {
    uint8_t* dctx = ds_ctx ? ds_ctx : v2_vm_shadow_ds;
    if (!v2_data_handle) {
        v2_data_handle = v2_open_data_dat();
        if (!v2_data_handle) return 0;
    }
    if (chunk_id == 0xFFFA) return 0; // special: no-op

    // Read chunk table entry: seek to chunk_id * 4
    uint32_t table_offset = (uint32_t)chunk_id * 4;
    if (fseek(v2_data_handle, table_offset, SEEK_SET)) {
        v2_fatal_10dba(dctx, 0x2CE7, v2_dos_err_seek(errno));
        return 0;
    }

    // Read 8 bytes: offset (4) + next_offset (4)
    // Original sub_10982: fread(raddr(ds,0x2BB4), 8, 1, data_handle)
    uint8_t header[8];
    if (fread(header, 8, 1, v2_data_handle) != 1) {
        int err = errno;
        if (ferror(v2_data_handle)) v2_fatal_10dba(dctx, 0x2CE7, v2_dos_err_read(err));
        return 0;
    }
    uint32_t chunk_offset = *(uint32_t*)(header);
    uint32_t next_offset = *(uint32_t*)(header + 4);
    uint32_t compressed_size = next_offset - chunk_offset;
    // Write header to the DS context (orig sub_10982 writes ds:0x2BB4)
    memcpy(dctx + DS_CHUNK_HDR, header, 8);
    v2_gs_evac_mirror_span(dctx, DS_CHUNK_HDR, 8);  // stage-4 bridge: bulk header write

    // Seek to chunk data
    if (fseek(v2_data_handle, chunk_offset, SEEK_SET)) {
        v2_fatal_10dba(dctx, 0x2CE7, v2_dos_err_seek(errno));
        return 0;
    }

    // Read decompressed size (first 2 bytes)
    // Original: fread(raddr(ds,0x2BBC), 2, 1, data_handle)
    uint16_t decompressed_size;
    if (fread(&decompressed_size, 2, 1, v2_data_handle) != 1) {
        int err = errno;
        if (ferror(v2_data_handle)) v2_fatal_10dba(dctx, 0x2CE7, v2_dos_err_read(err));
        return 0;
    }
    v2gs(dctx).decomp_size(decompressed_size);

    // Original sub_10982: ecx = compressed_size (including 2-byte header already read).
    // After reading the 2-byte header, file position = chunk_offset + 2.
    // Original reads CX (the LOW 16 BITS of ecx) bytes from that position into
    // FS:0x1000 — 2 bytes more than the actual compressed data (spills into the
    // next chunk's first bytes; harmless, the decompressor stops on dx underflow).
    static uint8_t comp_buf[0x10000];
    uint32_t eax_check = compressed_size >> 4;    // orig: SHR eax,4 (32-bit)
    if (eax_check >= 0x0B08) {
        // Orig loc_1098e: sub_10dba with message 2D05 and error code zero.
        // It does not return in production; the fn-test isolator soft-exits.
        fprintf(stderr, "V2-CHUNK-FATAL: id=0x%X compressed=%u >= 0xB080 — orig would "
                "abort via sub_10dba (chunk too big)\n", chunk_id, compressed_size);
        v2_fatal_10dba(dctx, 0x2D05, 0);
        return 0;
    }
    // Original: fread(fs:0x1000, cx, 1, data_handle), cx = low 16 bits of ecx.
    uint32_t fs_read_size = (uint16_t)compressed_size;
    size_t read = fread(v2_vm_shadow_fs + 0x1000, 1, fs_read_size, v2_data_handle);
    int read_err = errno;
    if (read < fs_read_size && ferror(v2_data_handle)) {
        v2_fatal_10dba(dctx, 0x2CE7, v2_dos_err_read(read_err));
        return 0;
    }
    // Zero shadow_fs[0..0xFFF] — original: memset(ds:0, 0, 0x800 words)
    memset(v2_vm_shadow_fs, 0, 0x1000);
    // Copy to comp_buf for LZSS decompression
    if (read > 0) memcpy(comp_buf, v2_vm_shadow_fs + 0x1000, read);
    printf("V2-CHUNK: id=0x%X use_fs_temp comp=%d decomp=%d\n", chunk_id, (int)fs_read_size, decompressed_size);
    if (read == 0) return 0;
    bool use_fs_temp = true;   // ring lives in shadow FS (orig: ds = [ds:0x2E69])

    // LZSS decompress. When using FS as temp, the sliding window (ring buffer)
    // is written to shadow_fs[0..0xFFF] — replicating the original's ds:[bx] writes.
    if (chunk_id == 0x1AA) {
        v2_lzss_trace = true;
        fprintf(stderr, "V2-CHUNK-LZSS: chunk 0x1AA decomp=%d comp=%d use_fs=%d\n", decompressed_size, (int)compressed_size, use_fs_temp);
    }
    auto result = v2_lzss_decompress(comp_buf, dest, decompressed_size,
                              use_fs_temp ? v2_vm_shadow_fs : nullptr);
    if (chunk_id == 0x1AA) {
        v2_lzss_trace = false;
        // Compare decompressed output with orig segment IMMEDIATELY
        if (v2_m2c_base && v2_vm_real_ds_ptr) {
            uint16_t gs_seg = *(uint16_t*)(v2_vm_real_ds_ptr + 0x2E5D);
            if (gs_seg) {
                uint8_t* orig_gs = v2_m2c_base + (uint32_t)gs_seg * 16;
                fprintf(stderr, "V2-LZSS-IMMED: orig_gs[0..7]: %02X %02X %02X %02X %02X %02X %02X %02X\n",
                    orig_gs[0],orig_gs[1],orig_gs[2],orig_gs[3],orig_gs[4],orig_gs[5],orig_gs[6],orig_gs[7]);
                fprintf(stderr, "V2-LZSS-IMMED: v2_dest[0..7]: %02X %02X %02X %02X %02X %02X %02X %02X\n",
                    dest[0],dest[1],dest[2],dest[3],dest[4],dest[5],dest[6],dest[7]);
            }
        }
    }
    v2_chunk_trace_note('C', chunk_id, dest, result, __builtin_return_address(0));
    // stage-4 bridge: chunk payloads land straight in a DS image (fread +
    // LZSS write dest directly). When dest is inside the canonical shadow,
    // refresh the members it covers — closes EVERY read_chunk call site at
    // once (the per-site spans at 5636/5825/7357 become harmless dupes).
    if (v2_gs_evac_canonical && dest >= v2_gs_evac_canonical
        && dest < v2_gs_evac_canonical + 0x10000)
        v2_gs_evac_mirror_span(v2_gs_evac_canonical,
                               (uint32_t)(dest - v2_gs_evac_canonical), result);
    return result;
}

// Unit-31 wrappers: run v2_read_chunk against a caller buffer and expose the
// v2 side effects the runner compares (ring = shadow FS window, the ds:0x2BB4
// header mirror). v2_fntest_set_data_file_v2 switches the v2 file handle to a
// synthetic fixture (paired with the oracle-side v2_fntest_set_data_file).
int v2_fntest_set_data_file_v2(const char* path) {
    if (v2_data_handle) { fclose(v2_data_handle); v2_data_handle = nullptr; }
    v2_data_handle = fopen(path, "rb");
    return v2_data_handle ? 1 : 0;
}
// Unit-32: raw-chunk read (sub_10cd8's file half). hdr10_out = 8-byte table
// entry + plane_size; returns plane_size (0 on failure/0xFFFA).
uint32_t v2_fntest_call_raw_chunk(uint16_t chunk_id, uint8_t* dest,
                                             uint8_t* hdr10_out) {
    memset(hdr10_out, 0, 10);
    uint16_t ps = v2_read_raw_chunk(chunk_id, dest, 0x40000, hdr10_out);
    *(uint16_t*)(hdr10_out + 8) = ps;
    return ps;
}
uint32_t v2_fntest_call_read_chunk(uint16_t chunk_id, uint8_t* dest,
                                              uint8_t* ring_out, uint8_t* hdr10_out) {
    memset(v2_vm_shadow_fs, 0, 0x1000);          // deterministic ring baseline per case
    memset(v2_vm_shadow_ds + DS_CHUNK_HDR, 0, 10);     // header mirror baseline
    v2_gs_evac_mirror_span(v2_vm_shadow_ds, DS_CHUNK_HDR, 10);
    uint32_t n = v2_read_chunk(chunk_id, dest, 0x10000);
    memcpy(ring_out, v2_vm_shadow_fs, 0x1000);
    memcpy(hdr10_out, v2_vm_shadow_ds + DS_CHUNK_HDR, 10);
    return n;
}

// sub_10cd8: read raw chunk (no LZSS decompression).
// Reads plane_size (2 bytes) + raw data (plane_size * 4 bytes) from DATA.DAT.
// Returns plane_size. dest receives raw plane data (plane_size * 4 bytes).
static uint16_t v2_read_raw_chunk_archive(uint16_t chunk_id, uint8_t* dest, uint32_t max_size,
                                          uint8_t* hdr8_out);
uint16_t v2_read_raw_chunk(uint16_t chunk_id, uint8_t* dest, uint32_t max_size,
                                  uint8_t* hdr8_out /* = nullptr */) {
    // Stage 5.2: open-asset path (see v2_read_chunk). Raw records store the
    // u16 plane_size in the same slot the LZSS records keep decomp_size.
    {
        if (v2_assets_on()) {
            static uint8_t rrec[0x20000];
            uint8_t hdr8[8]; uint16_t psz = 0;
            uint32_t clen = v2_assets_read(chunk_id, hdr8, &psz, rrec, sizeof(rrec));
            if (clen >= 2) {
                if (hdr8_out) memcpy(hdr8_out, hdr8, 8);
                uint32_t data_size = (uint32_t)psz * 4;
                if (data_size > max_size) data_size = max_size;
                uint32_t avail = clen - 2;
                if (data_size > avail) data_size = avail;
                memcpy(dest, rrec + 2, data_size);
                v2_chunk_trace_note('R', chunk_id, dest, data_size, __builtin_return_address(0));
                if (v2_gs_evac_canonical && dest >= v2_gs_evac_canonical
                    && dest < v2_gs_evac_canonical + 0x10000)
                    v2_gs_evac_mirror_span(v2_gs_evac_canonical,
                                           (uint32_t)(dest - v2_gs_evac_canonical), data_size);
                return psz;
            }
        }
    }
    return v2_read_raw_chunk_archive(chunk_id, dest, max_size, hdr8_out);
}

static uint16_t v2_read_raw_chunk_archive(uint16_t chunk_id, uint8_t* dest, uint32_t max_size,
                                          uint8_t* hdr8_out) {
    if (!v2_data_handle) {
        v2_data_handle = v2_open_data_dat();
        if (!v2_data_handle) return 0;
    }
    if (chunk_id == 0xFFFA) return 0;

    // Read chunk table entry
    uint32_t table_offset = (uint32_t)chunk_id * 4;
    if (fseek(v2_data_handle, table_offset, SEEK_SET)) return 0;

    uint8_t header[8];
    if (fread(header, 8, 1, v2_data_handle) != 1) return 0;
    uint32_t chunk_offset = *(uint32_t*)(header);
    if (hdr8_out) memcpy(hdr8_out, header, 8);

    // Seek to chunk data
    if (fseek(v2_data_handle, chunk_offset, SEEK_SET)) return 0;

    // Read plane_size (2 bytes)
    uint16_t plane_size;
    if (fread(&plane_size, 2, 1, v2_data_handle) != 1) return 0;

    // Read raw plane data (plane_size * 4 bytes)
    uint32_t data_size = (uint32_t)plane_size * 4;
    if (data_size > max_size) data_size = max_size;
    if (fread(dest, 1, data_size, v2_data_handle) != data_size) return 0;

    v2_chunk_trace_note('R', chunk_id, dest, data_size, __builtin_return_address(0));
    // stage-4 bridge: same as v2_read_chunk — raw payloads into the DS image.
    if (v2_gs_evac_canonical && dest >= v2_gs_evac_canonical
        && dest < v2_gs_evac_canonical + 0x10000)
        v2_gs_evac_mirror_span(v2_gs_evac_canonical,
                               (uint32_t)(dest - v2_gs_evac_canonical), data_size);
    return plane_size;
}
