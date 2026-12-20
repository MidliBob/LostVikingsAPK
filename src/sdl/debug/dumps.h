// dumps.h — what dumps.cpp gives the other files: where a debug dump with a name of its own goes.
#pragma once
#include <cstddef>

namespace dbg {
// The directory of the dumps the sources name themselves — v2_cc_trace.log, ladder_f<frame>.ppm, the pictures of a
// render divergence (a variable that takes a path, like V2_FLIP_DUMP=<dir>:<from>-<to>, puts its files there
// instead): V2_DUMP_DIR when it is set to something, the system's temporary directory otherwise — TMPDIR or /tmp;
// on Windows TMP, TEMP, or the working directory. No separator at its end. Taken once.
const char* dump_dir();
// "<dump_dir>/<name>" into buf, the name written printf's way; the answer is buf, so the call can stand where the
// path is needed: fopen(dbg::dump_path(path, sizeof path, "ladder_f%d.ppm", frame), "wb").
const char* dump_path(char* buf, size_t size, const char* name, ...);
}
