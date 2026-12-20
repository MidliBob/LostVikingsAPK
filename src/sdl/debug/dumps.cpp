// dumps.cpp — where a debug dump with a name of its own goes (debug/dumps.h): one directory for all of them, the
// user's choice or the system's temporary directory. A fixed /tmp exists on no Windows machine and is shared by
// every run on any other: a stand that reads a dump back sets V2_DUMP_DIR to a directory of its own.
#include <cstdarg>
#include <cstdio>
#include <string>
#include "debug/dumps.h"
#include "debug/vars.h"

const char* dbg::dump_dir() {
    static const std::string dir = [] {
        std::string d;
        if (dbg::has_value("V2_DUMP_DIR")) d = dbg::var("V2_DUMP_DIR");
#ifdef _WIN32
        else if (dbg::has_value("TMP")) d = dbg::var("TMP");
        else if (dbg::has_value("TEMP")) d = dbg::var("TEMP");
        else d = ".";
#else
        else if (dbg::has_value("TMPDIR")) d = dbg::var("TMPDIR");
        else d = "/tmp";
#endif
        while (d.size() > 1 && (d.back() == '/' || d.back() == '\\')) d.pop_back();
        return d;
    }();
    return dir.c_str();
}

const char* dbg::dump_path(char* buf, size_t size, const char* name, ...) {
    if (size == 0) return buf;
    const int n = snprintf(buf, size, "%s/", dump_dir());
    if (n > 0 && (size_t)n < size) {
        va_list ap;
        va_start(ap, name);
        vsnprintf(buf + n, size - (size_t)n, name, ap);
        va_end(ap);
    }
    return buf;
}
