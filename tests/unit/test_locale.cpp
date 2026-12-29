// test_locale.cpp — the language table (app/locale.h) with the built-in banks of
// src/sdl/app/locale_builtin.inc: the scan finds "ru" whether the content pack is
// there or not (the asset store reads nothing without it), slot 0 stays the original
// English, and no code stands twice — the external bank wins over the built-in one.
// v2_locale_activate is not called: it needs a GameState.
#include <cstring>
#include "unit.h"
#include "app/locale.h"
#include "v2_ui.h"        // v2_locale_count / v2_locale_code_at (app/locale.cpp)

UNIT_TEST(locale_scan_finds_builtin_ru) {
    v2_locale_scan();                       // safe without content: v2_assets_read returns 0
    const int n = v2_locale_count();
    CHECK(n >= 2);                          // "en" + at least the built-in "ru"
    CHECK_STR(v2_locale_code_at(0), "en");
    const int idx = v2_locale_index_of("ru");
    CHECK(idx > 0);
    CHECK_STR(v2_locale_code_at(idx), "ru");
    int dup = 0;
    for (int i = 0; i < n; i++) if (!strcmp(v2_locale_code_at(i), "ru")) dup++;
    CHECK_EQ(dup, 1);                       // one "ru": the external bank wins, no duplicate row
}
