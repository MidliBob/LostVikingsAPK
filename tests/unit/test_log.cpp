// The log's channels (src/sdl/app/log.h): what a value of V2_LOG chooses.
#include "unit.h"
#include "app/log.h"

namespace {
const int N = (int)Log::Count;
// the channels a list turns on, as a string of their first letters in the enumeration's order ('.' for one that is off)
std::string chosen(const char* list) {
    // main input net coop present ui state content sound snes sc55 mt32 midi game loop memory vm ail render probe
    static const char letters[] = "minc" "pus" "c" "s" "S5MI" "glevarP";
    bool on[N]; v2_log_choice(list, on);
    std::string s;
    for (int c = 0; c < N; c++) s += on[c] ? letters[c] : '.';
    return s;
}
const char* const ALL = "mincpuscsS5MIglevarP";
const char* const NONE = "....................";
}

UNIT_TEST(log_without_a_list_every_channel) {
    CHECK_STR(chosen(nullptr).c_str(), ALL);
    CHECK_STR(chosen("").c_str(), ALL);
    CHECK_STR(chosen("all").c_str(), ALL);
}

UNIT_TEST(log_none) {
    CHECK_STR(chosen("none").c_str(), NONE);
}

UNIT_TEST(log_names_alone) {
    CHECK_STR(chosen("net").c_str(),         "..n.................");
    CHECK_STR(chosen("net,sound").c_str(),   "..n.....s...........");
    CHECK_STR(chosen("main,mt32").c_str(),   "m..........M........");
    CHECK_STR(chosen("none,present").c_str(), "....p...............");
    CHECK_STR(chosen("render,probe").c_str(), "..................rP");
    CHECK_STR(chosen("game,ail").c_str(),     ".............g...a..");
}

UNIT_TEST(log_one_left_out) {
    CHECK_STR(chosen("-present").c_str(),        "minc.uscsS5MIglevarP");
    CHECK_STR(chosen("-present,-sound").c_str(), "minc.usc.S5MIglevarP");
    CHECK_STR(chosen("all,-net").c_str(),        "mi.cpuscsS5MIglevarP");
    CHECK_STR(chosen("-probe,-loop").c_str(),    "mincpuscsS5MIg.evar.");
    CHECK_STR(chosen("net,-net").c_str(),        NONE);
    CHECK_STR(chosen("none,+ui").c_str(),        ".....u..............");
}

UNIT_TEST(log_a_word_that_is_no_channel_is_passed_over) {
    CHECK_STR(chosen("-nothing").c_str(), ALL);
    CHECK_STR(chosen("nothing").c_str(), NONE);            // a list that begins with a name begins from none
    CHECK_STR(chosen("net,,sound,").c_str(), "..n.....s...........");
    CHECK_STR(chosen("ne").c_str(), NONE);                 // a name's beginning is not the name
}

UNIT_TEST(log_every_channel_answers_to_its_name_alone) {
    static const char* const names[] = { "main", "input", "net", "coop", "present", "ui", "state", "content", "sound", "snes", "sc55", "mt32", "midi",
                                         "game", "loop", "memory", "vm", "ail", "render", "probe" };
    CHECK_EQ(N, (int)(sizeof names / sizeof names[0]));
    for (int c = 0; c < N && c < (int)(sizeof names / sizeof names[0]); c++) {
        bool on[N]; v2_log_choice(names[c], on);
        for (int k = 0; k < N; k++) CHECK_EQ(on[k], k == c);
    }
}
