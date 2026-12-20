// unit_main.cpp — the unit tests of the port's pure parts (tests/unit/*.cpp), in one binary linked against the
// game's own objects: `make unit-tests`. Nothing of the game starts: no window, no DATA.DAT.
//   ./vikings_unit            every test
//   ./vikings_unit <word>     the tests whose name contains the word
#include <cstdio>
#include <cstring>
#include "unit.h"

int unit_checks = 0, unit_failed = 0;
static UnitTest* g_first = nullptr;
static UnitTest** g_last = &g_first;
static const char* g_current = "";

UnitTest::UnitTest(const char* name_, void (*run_)()) : name(name_), run(run_), next(nullptr) { *g_last = this; g_last = &next; }

void unit_fail(const char* file, int line, const char* what) {
    unit_failed++;
    fprintf(stderr, "FAIL %s (%s:%d): %s\n", g_current, file, line, what);
}

int main(int argc, char** argv) {
    int tests = 0;
    for (UnitTest* t = g_first; t; t = t->next) {
        if (argc > 1 && !strstr(t->name, argv[1])) continue;
        g_current = t->name;
        const int before = unit_failed;
        t->run();
        tests++;
        if (unit_failed != before) fprintf(stderr, "     %s: %d failed check(s)\n", t->name, unit_failed - before);
    }
    if (unit_failed) { printf("FAIL: %d of %d checks failed in %d tests\n", unit_failed, unit_checks, tests); return 1; }
    if (!tests) { printf("FAIL: no test ran\n"); return 1; }
    printf("PASS: %d tests, %d checks\n", tests, unit_checks);
    return 0;
}
