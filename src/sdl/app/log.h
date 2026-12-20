// log.h — what log.cpp gives the other files: the port's log lines, by channel. A line is written as its place
// words it — the tests read these lines — and the channel says whose it is; V2_LOG chooses the channels that are
// written (all of them without it), --log-channels lists them.
//     v2_log(Log::Net, "V2-NET: player %d joined\n", k);
// A report that must come out whatever was chosen is no log line and is printed directly: a fatal error and
// what it dumps before the process ends, a start-up failure, a usage or a listing, and a verdict — a difference
// from the original, a violated invariant, a self-test's result. The test mode's verification layer (verify/,
// the function tests, the headless judge) prints nothing else, and none of it is on a channel.
#pragma once
#include <cstdarg>

enum class Log : int {
    Main,       // the program: its command line, its start and its end, the test mode's window, the debug hooks
    Input,      // the keymap, the input recorder and replayer, the scripted controller
    Net,        // the lockstep: the lobby, the peers, the hashes
    Coop,       // the players of one game: their keys, vikings and cameras
    Present,    // the presenter: the window, the vsync lock, the pacing, the composition
    Ui,         // the options menu and what it asks of the game
    State,      // the game state: its typed fields, the state image (save, load, rewind), the golden dump
    Content,    // the content pack: level extensions, parallax, languages, the asset store
    Sound,      // the audio device and the OPL sink
    Snes,       // the console sound world
    Sc55,       // the SC-55 module
    Mt32,       // the MT-32 world
    Midi,       // the driver's MIDI events
    Game,       // the game inside it: the engine's start-up, the levels it loads, its quit
    Loop,       // the frame loop: its phases, a frame's time and delay, the hang watch
    Memory,     // the segments, the archive's chunks, the DOS memory blocks
    Vm,         // the script and animation machines and the generated executors
    Ail,        // the game's sound requests and the AIL driver: its boot, its sequences and timbres
    Render,     // the game's renderer: pages, tiles, sprites, the page lists
    Probe,      // the probes the investigations left in place (debug/probes*.cpp)
    Count
};

#if defined(__GNUC__) && !defined(_WIN32)
#define V2_LOG_FORMAT __attribute__((format(printf, 2, 3)))
#else
#define V2_LOG_FORMAT
#endif
// The channel is written (V2_LOG; every channel without it).
bool v2_log_on(Log channel);
// What a value of V2_LOG chooses: on[c] for each channel of the enumeration, (int)Log::Count of them. The words of
// the list are read left to right: `all` and `none` set every channel, a channel's name (or +name) turns it on,
// -name off; a list that begins with a name begins from none (V2_LOG=net,sound: those two alone). No list: all.
void v2_log_choice(const char* list, bool* on);
// A line, or a piece of one, to stderr — to stdout for v2_log_out: the stream its place wrote to before the
// channels, which a redirection of one of the two still finds it on.
void v2_log(Log channel, const char* format, ...) V2_LOG_FORMAT;
void v2_log_out(Log channel, const char* format, ...) V2_LOG_FORMAT;
void v2_log_v(Log channel, const char* format, va_list args);   // stderr, with the arguments of a variadic caller
// `--log-channels` among the arguments: the channels go to stdout, each with what it carries; true = they were
// printed (the program has nothing more to do).
bool v2_log_list_if_asked(int argc, char** argv);
