// log.cpp — the port's log lines by channel (app/log.h): the table of the channels, the choice V2_LOG makes
// among them, the three ways a line is written.
#include <cstdio>
#include <cstdarg>
#include <cstring>
#ifdef __ANDROID__
#include <android/log.h>
#endif
#include "app/log.h"
#include "debug/vars.h"

namespace {
#ifdef __ANDROID__
// The native app has no terminal: mirror the port's own log lines to logcat.
// The engine's direct printf/fflush diagnostics stay on stdout/stderr.
void android_log_line(const char* format, va_list args) {
    char line[2048];
    vsnprintf(line, sizeof line, format, args);
    __android_log_print(ANDROID_LOG_INFO, "V2", "%s", line);
}
#endif

struct Channel { const char* name; const char* what; };
// In the order of the enumeration.
const Channel k_channels[(int)Log::Count] = {
    { "main",    "the program: its command line, its start and its end, the test mode's window, the debug hooks" },
    { "input",   "the keymap, the input recorder and replayer, the scripted controller" },
    { "net",     "the lockstep: the lobby, the peers, the hashes" },
    { "coop",    "the players of one game: their keys, vikings and cameras" },
    { "present", "the presenter: the window, the vsync lock, the pacing, the composition" },
    { "ui",      "the options menu and what it asks of the game" },
    { "state",   "the game state: its typed fields, the state image (save, load, rewind), the golden dump" },
    { "content", "the content pack: level extensions, parallax, languages, the asset store" },
    { "sound",   "the audio device and the OPL sink" },
    { "snes",    "the console sound world" },
    { "sc55",    "the SC-55 module" },
    { "mt32",    "the MT-32 world" },
    { "midi",    "the driver's MIDI events" },
    { "game",    "the game inside it: the engine's start-up, the levels it loads, its quit" },
    { "loop",    "the frame loop: its phases, a frame's time and delay, the hang watch" },
    { "memory",  "the segments, the archive's chunks, the DOS memory blocks" },
    { "vm",      "the script and animation machines and the generated executors" },
    { "ail",     "the game's sound requests and the AIL driver: its boot, its sequences and timbres" },
    { "render",  "the game's renderer: pages, tiles, sprites, the page lists" },
    { "probe",   "the probes the investigations left in place (debug/probes*.cpp)" },
};

struct Choice {
    bool on[(int)Log::Count];
    Choice() { v2_log_choice(dbg::var("V2_LOG"), on); }
};
const Choice& choice() { static const Choice c; return c; }
}  // namespace

// V2_LOG=<word>[,<word>...], read left to right: `all` and `none` set every channel, a channel's name (or +name)
// turns it on, -name off. A list that begins with a name begins from none: V2_LOG=net,sound is those two alone.
// A word that is no channel is passed over.
void v2_log_choice(const char* list, bool* on) {
    const int n = (int)Log::Count;
    for (int c = 0; c < n; c++) on[c] = true;
    if (!list) return;
    bool first = true;
    for (const char* p = list; *p; ) {
        const char* end = p; while (*end && *end != ',') end++;
        const char* word = p; size_t len = (size_t)(end - p);
        bool turn_on = true, signed_word = false;
        if (len && (*word == '+' || *word == '-')) { turn_on = *word == '+'; signed_word = true; word++; len--; }
        const bool all = len == 3 && !strncmp(word, "all", 3), none = len == 4 && !strncmp(word, "none", 4);
        if (first && !signed_word && !all) for (int c = 0; c < n; c++) on[c] = false;
        if (all) { for (int c = 0; c < n; c++) on[c] = true; }
        else if (none) { for (int c = 0; c < n; c++) on[c] = false; }
        else for (int c = 0; c < n; c++)
            if (strlen(k_channels[c].name) == len && !strncmp(k_channels[c].name, word, len)) on[c] = turn_on;
        first = false;
        p = *end ? end + 1 : end;
    }
}

bool v2_log_on(Log channel) { return choice().on[(int)channel]; }

void v2_log(Log channel, const char* format, ...) {
    if (!v2_log_on(channel)) return;
    va_list args;
    va_start(args, format);
#ifdef __ANDROID__
    va_list aux;
    va_copy(aux, args);
    android_log_line(format, aux);
    va_end(aux);
#endif
    vfprintf(stderr, format, args);
    va_end(args);
}

void v2_log_out(Log channel, const char* format, ...) {
    if (!v2_log_on(channel)) return;
    va_list args;
    va_start(args, format);
#ifdef __ANDROID__
    va_list aux;
    va_copy(aux, args);
    android_log_line(format, aux);
    va_end(aux);
#endif
    vprintf(format, args);
    va_end(args);
}

void v2_log_v(Log channel, const char* format, va_list args) {
    if (!v2_log_on(channel)) return;
#ifdef __ANDROID__
    va_list aux;
    va_copy(aux, args);
    android_log_line(format, aux);
    va_end(aux);
#endif
    vfprintf(stderr, format, args);
}

bool v2_log_list_if_asked(int argc, char** argv) {
    bool asked = false;
    for (int i = 1; i < argc; i++) if (strcmp(argv[i], "--log-channels") == 0) asked = true;
    if (!asked) return false;
    printf("The channels of the log. V2_LOG=<name>[,<name>...] writes those alone; -<name> leaves one out\n"
           "(V2_LOG=-present,-sound), none silences them all. Without V2_LOG every channel is written.\n\n");
    for (const Channel& c : k_channels) printf("%-8s %s\n", c.name, c.what);
    return true;
}
