// The overlay's own text table (src/sdl/app/ui_text.h): every string in both
// languages, the same conversion directives in both, a glyph for every drawn
// character (7 rows of 5), and the width/language helpers.
#include <cstdint>
#include <cstring>
#include "unit.h"
#include "app/ui_text.h"

UNIT_TEST(ui_text_every_string_is_present) {
    for (int i = 0; i < uitext::S_COUNT; i++) {
        CHECK(uitext::str(i, uitext::En)[0] != 0);
        CHECK(uitext::str(i, uitext::Ru)[0] != 0);
    }
    CHECK_STR(uitext::str(uitext::S_TITLE, uitext::En), "OPTIONS  (F1/ESC CLOSE)");   // the EN strings are the overlay's original ones
    CHECK_STR(uitext::str(uitext::S_TITLE, uitext::Ru), "НАСТРОЙКИ  (F1/ESC ЗАКРЫТЬ)");
    CHECK_STR(uitext::str(uitext::S_UILANG, uitext::Ru), "ИНТЕРФЕЙС < %s >");         // the RU menu's value column: every value starts at column 11
    CHECK_STR(uitext::str(uitext::S_STATS, uitext::Ru), "СТАТИСТ.  [%s]");           // "СТАТИСТИКА" is 10 letters — no room for the space; EN's "STATS" is an abbreviation too
    CHECK_STR(uitext::str(uitext::S_BALANCE, uitext::Ru), "SNES БАЛ. [%s]");
    CHECK_STR(uitext::str(uitext::S_T_JOIN_FAILED, uitext::Ru), "ОШИБКА ПОДКЛЮЧЕНИЯ");
    CHECK_STR(uitext::str(uitext::S_N_HOST, uitext::Ru), "СЕТЬ: ХОСТ ПОРТ %d  ИГРОКИ %d/%d  ЗАДЕРЖКА %d");
    CHECK_STR(uitext::str(uitext::S_LOCK, uitext::Ru), "VSYNC ВКЛ %.2f ГЦ  ИЗМ %.2f ГЦ  ПОКАЗ %.2f МС");
}

UNIT_TEST(ui_text_the_directives_match) {
    char a[16], b[16];
    for (int i = 0; i < uitext::S_COUNT; i++) {
        const int na = uitext::spec_scan(uitext::str(i, uitext::En), a, 16);
        const int nb = uitext::spec_scan(uitext::str(i, uitext::Ru), b, 16);
        CHECK_EQ(na, nb);
        for (int k = 0; k < na; k++) CHECK_EQ(a[k], b[k]);
    }
    // the directive scan itself: flags, width, precision; the length modifiers are
    // skipped, so only the conversion characters come back (%lu -> 'u', not 'l')
    char s[16];
    CHECK_EQ(uitext::spec_scan("%d%% %05.2f %s %x %lu", s, 16), 5);
    CHECK_EQ(s[0], 'd'); CHECK_EQ(s[1], 'f'); CHECK_EQ(s[2], 's'); CHECK_EQ(s[3], 'x'); CHECK_EQ(s[4], 'u');
}

UNIT_TEST(ui_text_every_character_has_a_glyph) {
    for (int i = 0; i < uitext::S_COUNT; i++) {
        for (int lang = 0; lang < uitext::UiLangCount; lang++) {
            const char* c = uitext::str(i, lang);
            for (; *c;) {
                const uint32_t cp = uitext::utf8_next(c);
                const uitext::UiGlyph* g = uitext::glyph(cp);
                CHECK(g != nullptr);
                if (!g) continue;
                for (int r = 0; r < 7; r++) CHECK_EQ((int)strlen(g->rows[r]), 5);
            }
        }
    }
    // the folds: a-z -> A-Z, а-я -> А-Я, ё -> Ё; the Latin glyphs are the original bitmaps
    CHECK(uitext::glyph('a') == uitext::glyph('A'));
    CHECK(uitext::glyph(0x430) == uitext::glyph(0x410));   // а -> А
    CHECK(uitext::glyph(0x44F) == uitext::glyph(0x42F));   // я -> Я
    CHECK(uitext::glyph(0x451) == uitext::glyph(0x401));   // ё -> Ё
    CHECK(uitext::glyph('Z') != nullptr);
    CHECK(uitext::glyph(0x42F) != nullptr);                // Я
    CHECK(uitext::glyph('0') != nullptr);                  // a digit
    CHECK(uitext::glyph(0x0400) == nullptr);               // a code point that is not drawn
}

UNIT_TEST(ui_text_width_and_language) {
    CHECK_EQ(uitext::utf8_width("SETTINGS"), 8);
    CHECK_EQ(uitext::utf8_width("НАСТРОЙКИ"), 9);          // 9 code points, 18 UTF-8 bytes
    CHECK_EQ(uitext::utf8_width("СЕТЬ: ВЫКЛ"), 10);
    CHECK_STR(uitext::lang_code(uitext::En), "EN");
    CHECK_STR(uitext::lang_code(uitext::Ru), "RU");
    CHECK_EQ(uitext::lang_step(uitext::En, 1), uitext::Ru);
    CHECK_EQ(uitext::lang_step(uitext::Ru, 1), uitext::En);
    CHECK_EQ(uitext::lang_step(uitext::Ru, -1), uitext::En);
    CHECK_EQ(uitext::lang_step(uitext::En, 3), uitext::Ru);
    CHECK_EQ(uitext::lang_step(uitext::Ru, 5), uitext::En);
    CHECK_STR(uitext::str(-1, uitext::En), "");            // out of range: no string
    CHECK_STR(uitext::str(uitext::S_COUNT, uitext::Ru), "");
}
