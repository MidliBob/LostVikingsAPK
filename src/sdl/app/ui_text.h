// The overlay's own text and glyphs: every string the F1 menu, its toasts,
// the network status line and the synth statuses draw, in English (En, the
// default) and Russian (Ru), plus the 5x7 font both are drawn with (Latin and
// Cyrillic). The port's own option `ui_lang` picks the language (v2_options.cfg:
// ui_lang=0/1); it never touches the port's language setting, the sim string,
// recording, replays or the network. Everything here is header-only and
// SDL-free (the font bitmaps are strings), so the unit tests draw the real
// glyphs without an SDL build. The En strings are byte-identical to the ones the
// overlay drew before this table existed.
#pragma once
#include <cstdint>

namespace uitext {

enum UiLang : int { En = 0, Ru = 1 };
enum UiLangCount : int { UiLangCount = 2 };

// every string the overlay draws. The %-directives must match between the two
// languages (tests/unit/test_ui_text.cpp checks); identifiers (SNES, PC, SC-55,
// MT-32, XBRZ, HQX, VRR, VSYNC, KEYS 123, CO-OP, F1/F2/F3/F8, ENTER) stay as
// they are in both.
enum UiStr {
    // menu lines
    S_TITLE, S_PARALLAX, S_SCENES, S_BALANCE, S_VIKKEYS, S_LANG, S_UILANG,
    S_SMOOTH_HZ, S_SMOOTH_NOVSYNC, S_FINALE, S_FILTER, S_FILTER_SUB,
    S_SUBPIXEL_K, S_SUBPIXEL, S_MOTION, S_CAMERA, S_CAMERA_NEEDS, S_INTEGER,
    S_BORDER, S_WIDE, S_SOUND, S_MUSICVOL, S_SFXVOL, S_AUDIOBUF, S_AUDIOBUF_NEXT,
    S_PACING, S_FRAMEDLY_ON, S_FRAMEDLY, S_STATS, S_COOP, S_DELAY, S_HOST,
    S_JOIN_EDIT, S_JOIN, S_LEVEL, S_LEVEL_NOREADY, S_SAVE, S_LOAD, S_REWIND,
    // the stats overlay's lines
    S_LOCK, S_LOCK_NOMEAS, S_NOLOCK, S_PACING_STATS, S_SUBFRAMES, S_FRAME,
    S_PRESENTER, S_FRAMEDELAY, S_AUDIO,
    // toasts
    S_T_NOT_NET, S_T_NOT_REC, S_T_NOT_REPLAY, S_T_BALANCE, S_T_FINALE, S_T_WIDE,
    S_T_SOUND_SNES, S_T_SOUND_SC55, S_T_SOUND_MT32, S_T_SOUND_PC, S_T_AUDIOBUF,
    S_T_ALREADY_NET, S_T_HOSTING, S_T_HOST_FAILED, S_T_CONNECTING,
    S_T_JOIN_FAILED, S_T_HOST_LOBBY, S_T_CONNECTED, S_T_SCENE_SKIPPED,
    S_T_STATE_SAVED, S_T_SAVE_FAILED, S_T_ONLY_HOST, S_T_STATE_SENT,
    S_T_LOAD_FAILED, S_T_STATE_LOADED, S_T_LEVEL_JUMP, S_T_REWIND_EMPTY,
    // the network status line
    S_N_OFF, S_N_HOST, S_N_SOLO, S_N_PLAYER_RTT, S_N_PLAYER, S_N_ON, S_N_HOST_LOST,
    // the synth statuses
    S_SC55_OFF, S_SC55_ERR, S_SC55_RUNNING, S_MT32_OFF, S_MT32_NODIR,
    S_MT32_MISSING, S_MT32_SYNTHFAIL, S_MT32_NAME, S_MT32_TIMBRE_NOT,
    S_MT32_TIMBRE_AFTER, S_MT32_WORLD_SC55, S_MT32_CHUNKS, S_MT32_STARTING,
    S_MT32_WORLD_STARTING,
    // option values
    V_ON, V_OFF, V_ON_SP, V_OFF_SP, V_ON_T,
    V_SM_NONE, V_SM_AUTO, V_SM_ON,
    V_SS_NONE, V_SS_AUTO, V_SS_ON,
    V_F_NEAREST, V_F_SHARP, V_F_LINEAR, V_F_XBRZ, V_F_HQX, V_F_NONE,
    V_M_EXACT, V_M_ORIGINAL, V_C_SMOOTH, V_C_ORIGINAL,
    V_B_BLACK, V_B_GLOW, V_W_OFF,
    S_COUNT
};

struct UiStrPair { const char* en; const char* ru; };
inline const UiStrPair UI_STRS[S_COUNT] = {
    {"OPTIONS  (F1/ESC CLOSE)",           "НАСТРОЙКИ  (F1/ESC ЗАКРЫТЬ)"},
    {"PARALLAX  [%s]",                    "ПАРАЛЛАКС [%s]"},
    {"SCENES    [%s]",                    "СЦЕНЫ     [%s]"},
    {"SNES BAL. [%s]",                    "SNES БАЛ. [%s]"},
    {"KEYS 123  [%s]",                    "KEYS 123  [%s]"},
    {"LANGUAGE  < %s >",                  "ЯЗЫК      < %s >"},
    {"INTERFACE < %s >",                  "ИНТЕРФЕЙС < %s >"},
    {"SMOOTH    < %s >%s %.0f HZ",        "СГЛАЖ.    < %s >%s %.0f ГЦ"},
    {"SMOOTH    < %s >%s NO VSYNC",       "СГЛАЖ.    < %s >%s НЕТ VSYNC"},
    {"FINALE    [%s]",                    "ФИНАЛ     [%s]"},
    {"FILTER    < %s >%s",                "ФИЛЬТР    < %s >%s"},
    {"  (SUBPIXEL: SHARP)",               "  (СУБПИКС: РЕЗК)"},
    {"SUBPIXEL  [ON ]  K=%d",             "СУБПИКС.  [ВКЛ ]  K=%d"},
    {"SUBPIXEL  [%s]",                    "СУБПИКС.  [%s]"},
    {"MOTION    < %s >",                  "ДВИЖ.     < %s >"},
    {"CAMERA    < %s >%s",                "КАМЕРА    < %s >%s"},
    {"  (NEEDS SUBPIXEL)",                "  (НУЖЕН СУБПИКС)"},
    {"INT.SCALE [%s]",                    "МАСШТАБ   [%s]"},
    {"BORDER    < %s >",                  "РАМКА     < %s >"},
    {"WIDE      < %s >",                  "ШИРОТА    < %s >"},
    {"SOUND     < %s >",                  "ЗВУК      < %s >"},
    {"MUSIC VOL < %3d%% >",               "МУЗЫКА    < %3d%% >"},
    {"SFX VOL   < %3d%% >",               "ЭФФЕКТЫ   < %3d%% >"},
    {"AUDIO BUF < %d >%s",                "БУФЕР     < %d >%s"},
    {" (NEXT START)",                     " (СЛЕД. ЗАПУСК)"},
    {"PACING    < %s >",                  "ТЕМП      < %s >"},
    {"FRAME DLY [ON ]  %.1f MS",          "КАДР      [ВКЛ ]  %.1f МС"},
    {"FRAME DLY [%s]",                    "КАДР      [%s]"},
    {"STATS     [%s]",                    "СТАТИСТ.  [%s]"},
    {"CO-OP     < %d PLAYERS >",          "CO-OP     < %d ИГР. >"},
    {"DELAY     < %d READS >",            "ЗАДЕРЖ.   < %d ЧТ. >"},
    {"HOST GAME < PORT %d >  ENTER",      "ХОСТ      < ПОРТ %d >  ENTER"},
    {"JOIN      %s_",                     "ПОДКЛ.    %s_"},
    {"JOIN      %s  ENTER",               "ПОДКЛ.    %s  ENTER"},
    {"LEVEL     < %02d %s >  ENTER=GO",   "УРОВЕНЬ   < %02d %s >  ENTER=СТАРТ"},
    {"LEVEL     (NOT READY)",             "УРОВЕНЬ   (НЕ ГОТОВ)"},
    {"SAVE SLOT < %d >  ENTER (F2)",      "СЛОТ СОХР < %d >  ENTER (F2)"},
    {"LOAD SLOT < %d >  ENTER (F3)",      "СЛОТ ЗАГР < %d >  ENTER (F3)"},
    {"REWIND: HOLD F8",                   "ПЕРЕМОТКА: ДЕРЖАТЬ F8"},
    {"LOCK ON %.2f HZ  MEAS %.2f HZ  PRESENT %.2f MS", "VSYNC ВКЛ %.2f ГЦ  ИЗМ %.2f ГЦ  ПОКАЗ %.2f МС"},
    {"LOCK ON %.2f HZ  MEAS --  PRESENT %.2f MS",      "VSYNC ВКЛ %.2f ГЦ  ИЗМ --  ПОКАЗ %.2f МС"},
    {"NO VSYNC LOCK  TIMER 60 HZ  PRESENT %.2f MS",    "НЕТ VSYNC  ТАЙМЕР 60 ГЦ  ПОКАЗ %.2f МС"},
    {"PACING %s  SMOOTH %s %s  KX %d",                  "ТЕМП %s  СГЛАЖ %s %s  KX %d"},
    {"SUBFRAMES %d/FRAME  DROPS %u  DOUBLES %u  LATE %u", "ПОДКАДРЫ %d/КАДР  ПОТЕРИ %u  ДВОЙНЫЕ %u  ПОЗДНИЕ %u"},
    {"FRAME %.1f MS  WORK %.1f MS  SLOW %u",           "КАДР %.1f МС  РАБОТА %.1f МС  МЕДЛЕННЫЕ %u"},
    {"PRESENTER %.2f MS AFTER LATCH",                  "ПРЕЗЕНТЕР %.2f МС ПОСЛЕ ЗАХВАТА"},
    {"FRAME DELAY %.1f MS  LATE %u",                   "ЗАДЕРЖКА КАДРА %.1f МС  ПОЗДНИЕ %u"},
    {"AUDIO %d @ %d  UNDERRUNS %u  CLIP %u  CB OVER %u", "ЗВУК %d @ %d  НЕДОГРУЗКИ %u  КЛИПЫ %u  CB ПЕРЕГРУЗ %u"},
    {"NOT IN A NETWORK GAME",              "НЕ В СЕТЕВОЙ ИГРЕ"},
    {"NOT WHILE RECORDING",                "НЕ ВО ВРЕМЯ ЗАПИСИ"},
    {"NOT WHILE REPLAYING",                "НЕ ВО ВРЕМЯ ВОСПРОИЗВЕДЕНИЯ"},
    {"SNES BALANCE: NEXT LEVEL",           "SNES БАЛАНС: СЛЕД. УРОВЕНЬ"},
    {"FINALE: NEXT LOAD",                  "ФИНАЛ: СЛЕД. ЗАГРУЗКА"},
    {"WIDE: NEXT LEVEL",                   "ШИРОТА: СЛЕД. УРОВЕНЬ"},
    {"SOUND: SNES (NEXT LEVEL)",           "ЗВУК: SNES (СЛЕД. УРОВЕНЬ)"},
    {"SOUND: SC-55",                       "ЗВУК: SC-55"},
    {"SOUND: MT-32",                       "ЗВУК: MT-32"},
    {"SOUND: PC",                          "ЗВУК: PC"},
    {"AUDIO BUF: NEXT START",              "БУФЕР: СЛЕД. ЗАПУСК"},
    {"ALREADY IN A NETWORK GAME",          "УЖЕ В СЕТЕВОЙ ИГРЕ"},
    {"HOSTING - PLAYERS MAY JOIN",         "ХОСТ - ИГРОКИ МОГУТ ПОДКЛЮЧИТЬСЯ"},
    {"HOST FAILED",                        "ХОСТ НЕ ЗАПУЩЕН"},
    {"CONNECTING...",                      "ПОДКЛЮЧЕНИЕ..."},
    {"JOIN FAILED",                        "ОШИБКА ПОДКЛЮЧЕНИЯ"},
    {"HOST IN LOBBY: USE --JOIN",          "ХОСТ В ЛОББИ: НУЖЕН --JOIN"},
    {"CONNECTED - SYNCING",                "ПОДКЛЮЧЕНО - СИНХРОНИЗАЦИЯ"},
    {"SCENE SKIPPED",                      "СЦЕНА ПРОПУЩЕНА"},
    {"STATE SAVED",                        "СОСТОЯНИЕ СОХРАНЕНО"},
    {"SAVE FAILED",                        "ОШИБКА СОХРАНЕНИЯ"},
    {"ONLY THE HOST LOADS",                "ЗАГРУЖАЕТ ТОЛЬКО ХОСТ"},
    {"STATE SENT TO ALL",                  "СОСТОЯНИЕ ОТПРАВЛЕНО ВСЕМ"},
    {"LOAD FAILED",                        "ОШИБКА ЗАГРУЗКИ"},
    {"STATE LOADED",                       "СОСТОЯНИЕ ЗАГРУЖЕНО"},
    {"LEVEL JUMP",                         "ПЕРЕХОД НА УРОВЕНЬ"},
    {"REWIND: EMPTY",                      "ПЕРЕМОТКА: ПУСТО"},
    {"NET: OFF",                           "СЕТЬ: ВЫКЛ"},
    {"NET: HOST PORT %d  %d/%d PLAYERS  DELAY %d", "СЕТЬ: ХОСТ ПОРТ %d  ИГРОКИ %d/%d  ЗАДЕРЖКА %d"},
    {"NET: SOLO LOCKSTEP  DELAY %d",       "СЕТЬ: СОЛО-ЛОКСТЕП  ЗАДЕРЖКА %d"},
    {"NET: PLAYER %d OF %d  %s  PING %d MS", "СЕТЬ: ИГРОК %d ИЗ %d  %s  ПИНГ %d МС"},
    {"NET: PLAYER %d OF %d  %s",           "СЕТЬ: ИГРОК %d ИЗ %d  %s"},
    {"ON",                                 "В СЕТИ"},
    {"HOST LOST",                          "ХОСТ ПОТЕРЯН"},
    {"SC-55: off",                         "SC-55: выкл"},
    {"SC-55: %s",                          "SC-55: %s"},
    {"SC-55: %s running",                  "SC-55: %s работает"},
    {"MT-32: off",                         "MT-32: выкл"},
    {"MT-32: no ROM dir %s (MT32_CONTROL.ROM + MT32_PCM.ROM)", "MT-32: нет каталога ROM %s (MT32_CONTROL.ROM + MT32_PCM.ROM)"},
    {"MT-32: %s missing in %s",            "MT-32: %s отсутствует в %s"},
    {"MT-32: synth open failed",           "MT-32: синтезатор не открыт"},
    {"MT-32: %s",                          "MT-32: %s"},
    {"MT-32: timbre %02X/%02X is not in the bank", "MT-32: тембр %02X/%02X отсутствует в банке"},
    {"MT-32: timbre %02X/%02X asked for after the preload", "MT-32: тембр %02X/%02X запрошен после предзагрузки"},
    {"MT-32 world -> SC-55",               "MT-32 мир -> SC-55"},
    {"MT-32: chunks unavailable (1CF:%u 20F:%u 20A:%u 215:%u)", "MT-32: блоки данных недоступны (1CF:%u 20F:%u 20A:%u 215:%u)"},
    {"MT-32: starting",                    "MT-32: запуск"},
    {"MT-32 world -> SC-55: starting",     "MT-32 мир -> SC-55: запуск"},
    {"ON ",                                "ВКЛ "},
    {"OFF",                                "ВЫКЛ"},
    {" ON ",                               " ВКЛ "},
    {" OFF",                               " ВЫКЛ"},
    {"ON",                                 "ВКЛ"},
    {"NONE",                               "НЕТ "},
    {"AUTO",                               "АВТО"},
    {"ON  ",                               "ВКЛ "},
    {"NONE",                               "НЕТ"},
    {"AUTO",                               "АВТО"},
    {"ON",                                 "ВКЛ"},
    {"NEAREST",                            "БЛИЗ   "},
    {"SHARP  ",                            "РЕЗК   "},
    {"LINEAR ",                            "ГЛАДК  "},
    {"XBRZ   ",                            "XBRZ   "},
    {"HQX    ",                            "HQX    "},
    {"NONE   ",                            "НЕТ    "},
    {"EXACT   ",                           "ТОЧНО   "},
    {"ORIGINAL",                           "ИСХОДН. "},
    {"SMOOTH  ",                           "ПЛАВН.  "},
    {"ORIGINAL",                           "ИСХОДН. "},
    {"BLACK",                              "ЧЁРН."},
    {"GLOW ",                              "СВЕЧ."},
    {"OFF  ",                              "ВЫКЛ "},
};

inline const char* str(int id, int lang) {
    if (id < 0 || id >= S_COUNT) return "";
    return lang == Ru ? UI_STRS[id].ru : UI_STRS[id].en;
}

// the language as it is shown: "EN" / "RU"
inline const char* lang_code(int lang) { return lang == Ru ? "RU" : "EN"; }
// one step on the language cycle (d steps on, wraps around both ends)
inline int lang_step(int lang, int d) {
    const int n = ((lang % UiLangCount) + UiLangCount) % UiLangCount;
    return (n + d % UiLangCount + UiLangCount) % UiLangCount;
}

// the conversion directives of a printf format, in order, skipping %% and any
// flags/width/precision/length modifiers (tests check the two languages match)
inline int spec_scan(const char* s, char* out, int cap) {
    int n = 0;
    for (const char* c = s; *c; c++) {
        if (*c != '%') continue;
        const char* d = c + 1;
        for (; *d == '-' || *d == '+' || *d == ' ' || *d == '#' || *d == '0'; d++) {}
        for (; *d >= '0' && *d <= '9'; d++) {}
        if (*d == '.') { d++; for (; *d >= '0' && *d <= '9'; d++) {} }
        for (; *d == 'l' || *d == 'h' || *d == 'z' || *d == 'j'; d++) {}
        if (*d == 'L') d++;
        if (*d == 'q' || *d == 't') d++;
        if (!*d) break;
        if (*d == '%') { c = d; continue; }
        if (n < cap) out[n] = *d;
        n++;
        c = d;
    }
    return n;
}

// ------------------------------------------------------------- the font ----
// Each glyph is 7 rows of 5 characters; '#' is a pixel. The Latin bitmaps are
// the ones the overlay always drew (unchanged); the Cyrillic ones are new, in
// the same style. Letters that look the same in both scripts share a bitmap:
// А=A, В=B, Е=E, К=K, М=M, Н=H, О=O, Р=P, С=C, Т=T, Х=X.
struct UiGlyph { uint32_t cp; const char* rows[7]; };
inline const UiGlyph UI_FONT[] = {
    // Latin + punctuation — the overlay's original bitmaps, verbatim
    {'A', {" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'B', {"#### ", "#   #", "#   #", "#### ", "#   #", "#   #", "#### "}},
    {'C', {" ####", "#    ", "#    ", "#    ", "#    ", "#    ", " ####"}},
    {'D', {"#### ", "#   #", "#   #", "#   #", "#   #", "#   #", "#### "}},
    {'E', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#####"}},
    {'F', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#    "}},
    {'G', {" ####", "#    ", "#    ", "# ###", "#   #", "#   #", " ####"}},
    {'H', {"#   #", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'I', {"#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "#####"}},
    {'J', {"    #", "    #", "    #", "    #", "    #", "#   #", " ### "}},
    {'K', {"#   #", "#  # ", "# #  ", "##   ", "# #  ", "#  # ", "#   #"}},
    {'L', {"#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"}},
    {'M', {"#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"}},
    {'N', {"#   #", "##  #", "# # #", "#  ##", "#   #", "#   #", "#   #"}},
    {'O', {" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'P', {"#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "}},
    {'Q', {" ### ", "#   #", "#   #", "#   #", "# # #", "#  # ", " ## #"}},
    {'R', {"#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"}},
    {'S', {" ####", "#    ", "#    ", " ### ", "    #", "    #", "#### "}},
    {'T', {"#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'U', {"#   #", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'V', {"#   #", "#   #", "#   #", "#   #", "#   #", " # # ", "  #  "}},
    {'W', {"#   #", "#   #", "#   #", "# # #", "# # #", "## ##", "#   #"}},
    {'X', {"#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"}},
    {'Y', {"#   #", "#   #", " # # ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'Z', {"#####", "    #", "   # ", "  #  ", " #   ", "#    ", "#####"}},
    {'0', {" ### ", "#   #", "#  ##", "# # #", "##  #", "#   #", " ### "}},
    {'1', {"  #  ", " ##  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'2', {" ### ", "#   #", "    #", "   # ", "  #  ", " #   ", "#####"}},
    {'3', {"#####", "   # ", "  #  ", "   # ", "    #", "#   #", " ### "}},
    {'4', {"   # ", "  ## ", " # # ", "#  # ", "#####", "   # ", "   # "}},
    {'5', {"#####", "#    ", "#### ", "    #", "    #", "#   #", " ### "}},
    {'6', {"  ## ", " #   ", "#    ", "#### ", "#   #", "#   #", " ### "}},
    {'7', {"#####", "    #", "   # ", "  #  ", " #   ", " #   ", " #   "}},
    {'8', {" ### ", "#   #", "#   #", " ### ", "#   #", "#   #", " ### "}},
    {'9', {" ### ", "#   #", "#   #", " ####", "    #", "   # ", " ##  "}},
    {' ', {"     ", "     ", "     ", "     ", "     ", "     ", "     "}},
    {':', {"     ", "  #  ", "  #  ", "     ", "  #  ", "  #  ", "     "}},
    {'-', {"     ", "     ", "     ", "#####", "     ", "     ", "     "}},
    {'[', {" ### ", " #   ", " #   ", " #   ", " #   ", " #   ", " ### "}},
    {']', {" ### ", "   # ", "   # ", "   # ", "   # ", "   # ", " ### "}},
    {'<', {"   # ", "  #  ", " #   ", "#    ", " #   ", "  #  ", "   # "}},
    {'>', {" #   ", "  #  ", "   # ", "    #", "   # ", "  #  ", " #   "}},
    {'=', {"     ", "     ", "#####", "     ", "#####", "     ", "     "}},
    {'(', {"   # ", "  #  ", " #   ", " #   ", " #   ", "  #  ", "   # "}},
    {')', {" #   ", "  #  ", "   # ", "   # ", "   # ", "  #  ", " #   "}},
    {'.', {"     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "}},
    {'/', {"    #", "    #", "   # ", "  #  ", " #   ", "#    ", "#    "}},
    // new: the percent (the volume lines draw it), a comma, and the three the
    // original strings contain but the original font never drew (underscore, at, plus)
    {'%', {" ##  ", "#  # ", "   # ", " #   ", "#  # ", " ##  ", "     "}},
    {',', {"     ", "     ", "     ", "     ", " ##  ", "  #  ", " #   "}},
    {'_', {"     ", "     ", "     ", "     ", "     ", "     ", "#####"}},
    {'+', {"     ", "  #  ", "  #  ", "#####", "  #  ", "  #  ", "     "}},
    {'@', {" ### ", "#   #", "# ###", "# # #", "# ###", "#    ", " ### "}},
    // Cyrillic capital letters, same 5x7 style (А=A, В=B, Е=E, К=K, М=M, Н=H, О=O, Р=P, С=C, Т=T, Х=X)
    {0x401, {" # # ", "#####", "#    ", "#### ", "#    ", "#    ", "#####"}}, // Ё
    {0x410, {" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}}, // А
    {0x411, {"#####", "#    ", "#    ", "#### ", "#   #", "#   #", "#### "}}, // Б
    {0x412, {"#### ", "#   #", "#   #", "#### ", "#   #", "#   #", "#### "}}, // В
    {0x413, {"#### ", "#    ", "#    ", "#    ", "#    ", "#    ", "#    "}}, // Г
    {0x414, {" ####", " #  #", " #  #", " #  #", " #  #", "#####", "#   #"}}, // Д
    {0x415, {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#####"}}, // Е
    {0x416, {"# # #", "# # #", "# # #", "#####", "# # #", "# # #", "# # #"}}, // Ж
    {0x417, {" ### ", "#   #", "    #", " ### ", "    #", "#   #", " ### "}}, // З
    {0x418, {"#   #", "#  ##", "# # #", "##  #", "#   #", "#   #", "#   #"}}, // И
    {0x419, {" # # ", "#   #", "#  ##", "# # #", "##  #", "#   #", "#   #"}}, // Й
    {0x41A, {"#   #", "#  # ", "# #  ", "##   ", "# #  ", "#  # ", "#   #"}}, // К
    {0x41B, {"  ###", " #  #", "#   #", "#   #", "#   #", "#   #", "#   #"}}, // Л
    {0x41C, {"#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"}}, // М
    {0x41D, {"#   #", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}}, // Н
    {0x41E, {" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}}, // О
    {0x41F, {"#####", "#   #", "#   #", "#   #", "#   #", "#   #", "#   #"}}, // П
    {0x420, {"#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "}}, // Р
    {0x421, {" ### ", "#   #", "#    ", "#    ", "#    ", "#   #", " ### "}}, // С
    {0x422, {"#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "}}, // Т
    {0x423, {"#   #", "#   #", "#   #", " ####", "   # ", "  #  ", " #   "}}, // У
    {0x424, {"  #  ", " ### ", "# # #", "# # #", "# # #", " ### ", "  #  "}}, // Ф
    {0x425, {"#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"}}, // Х
    {0x426, {"#   #", "#   #", "#   #", "#   #", "#   #", "#####", "    #"}}, // Ц
    {0x427, {"#   #", "#   #", "#   #", " ####", "    #", "    #", "    #"}}, // Ч
    {0x428, {"# # #", "# # #", "# # #", "# # #", "# # #", "# # #", "#####"}}, // Ш
    {0x429, {"# # #", "# # #", "# # #", "# # #", "# # #", "#####", "    #"}}, // Щ
    {0x42A, {"###  ", " #   ", " ####", " #  #", " #  #", " #  #", " ####"}}, // Ъ
    {0x42B, {"#   #", "#   #", "### #", "# # #", "# # #", "# # #", "### #"}}, // Ы
    {0x42C, {"#    ", "#    ", "#### ", "#  # ", "#  # ", "#  # ", "#### "}}, // Ь
    {0x42D, {" ####", "#   #", "    #", " ### ", "    #", "#   #", " ####"}}, // Э
    {0x42E, {"# ###", "# # #", "# # #", "# # #", "# # #", "# # #", "# ###"}}, // Ю
    {0x42F, {" ####", "#   #", "#   #", " ####", "  # #", " #  #", "#   #"}}, // Я
};

// the glyph of a code point: a-z folds to A-Z, the Cyrillic letters that look
// the same in both scripts fold to the Latin one (and ё -> Ё)
inline const UiGlyph* glyph(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') cp = cp - 'a' + 'A';
    if (cp >= 0x430 && cp <= 0x44F) cp = cp - 0x430 + 0x410; // а-я -> А-Я
    if (cp == 0x451) cp = 0x401;                              // ё -> Ё
    for (const UiGlyph& g : UI_FONT) if (g.cp == cp) return &g;
    return nullptr;
}

// UTF-8: the next code point, advancing p past its bytes
inline uint32_t utf8_next(const char*& p) {
    const unsigned char c = (unsigned char)*p;
    if (c < 0x80) { p++; return c; }
    if ((c & 0xE0) == 0xC0 && (unsigned char)p[1] != 0) { uint32_t v = ((c & 0x1F) << 6) | ((unsigned char)p[1] & 0x3F); p += 2; return v; }
    if ((c & 0xF0) == 0xE0 && (unsigned char)p[1] != 0 && (unsigned char)p[2] != 0) { uint32_t v = ((c & 0x0F) << 12) | (((unsigned char)p[1] & 0x3F) << 6) | ((unsigned char)p[2] & 0x3F); p += 3; return v; }
    if ((c & 0xF8) == 0xF0 && (unsigned char)p[1] != 0 && (unsigned char)p[2] != 0 && (unsigned char)p[3] != 0) { uint32_t v = ((c & 0x07) << 18) | (((unsigned char)p[1] & 0x3F) << 12) | (((unsigned char)p[2] & 0x3F) << 6) | ((unsigned char)p[3] & 0x3F); p += 4; return v; }
    p++; return c;
}

// the number of code points (drawn characters) of a UTF-8 string
inline int utf8_width(const char* s) {
    int n = 0;
    for (const char* c = s; *c;) { utf8_next(c); n++; }
    return n;
}

}  // namespace uitext
