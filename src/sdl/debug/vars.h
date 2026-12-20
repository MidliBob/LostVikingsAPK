// vars.h — what vars.cpp gives the other files: the environment variables the sources read. Every read goes
// through the functions below, and every name they are given stands in the table of vars.cpp — the form of its
// value, the builds that read it, what it does. `--debug-vars` prints the table of the build asked;
// tests/debug_vars_check.py holds the sources and the table together (`make debug-vars-check`).
//
// A function reads the environment at its call: a place that asks more than once keeps the answer —
//     static const bool trace = dbg::is_set("V2_LADDER_TRACE");
// The variables differ in how their value is taken, each as its first reader wrote it, and the functions keep the
// difference: is_set holds for V=0 and for an empty V too, is_one only for a value that begins with 1.
#pragma once
#include <cstdlib>

namespace dbg {
// The value, nullptr when the variable is not set — for a read with a form of its own (a path, a list, a range).
inline const char* var(const char* name) { return getenv(name); }
// The variable is set — to anything: 0 and the empty value too.
inline bool is_set(const char* name) { return var(name) != nullptr; }
// Its value begins with 1.
inline bool is_one(const char* name) { const char* e = var(name); return e && e[0] == '1'; }
// Its value begins with 0: the switch of something that is on without it.
inline bool is_zero(const char* name) { const char* e = var(name); return e && e[0] == '0'; }
// It is set and not empty.
inline bool has_value(const char* name) { const char* e = var(name); return e && e[0]; }
// The number it holds as atoi reads it (the leading decimal digits; 0 when there are none) — `otherwise` when the
// variable is not set.
inline int num_if_set(const char* name, int otherwise) { const char* e = var(name); return e ? atoi(e) : otherwise; }
// The same, an empty value counting as not set.
inline int num_if_value(const char* name, int otherwise) { const char* e = var(name); return (e && e[0]) ? atoi(e) : otherwise; }

// `--debug-vars` among the arguments: the variables this build reads go to stdout, each with the form of its value
// and what it does; true = they were printed (the program has nothing more to do).
bool list_if_asked(int argc, char** argv);
}
