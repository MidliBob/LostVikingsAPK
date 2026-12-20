// cli.h — what cli.cpp gives the other files: the command line read by a table of keys.
#pragma once
#include <cstdio>

// A key of the command line: `--name`, or `--name=<value>` when `value` says what it takes. Where the key's answer
// goes is one of four: a flag set, the value's text pointed at (the argument's own storage), a number read from it,
// or a function called with it.
struct CliKey {
    const char* name;                  // with its dashes: "--replay-input"
    const char* value;                 // what the usage calls the value ("<file>"); nullptr: the key takes none
    const char* what;                  // the key's line of the usage
    bool* flag = nullptr;              // a key without a value: set
    const char** text = nullptr;       // the value itself (an empty one too: `--keymap=`)
    int* number = nullptr;             // the value as atoi reads it
    void (*call)(const char* value) = nullptr;   // anything else; nullptr for a key without a value
};
// A table's rows, by where the answer goes.
constexpr CliKey cli_flag(const char* name, bool* flag, const char* what) { CliKey k{name, nullptr, what}; k.flag = flag; return k; }
constexpr CliKey cli_text(const char* name, const char* value, const char** text, const char* what) { CliKey k{name, value, what}; k.text = text; return k; }
constexpr CliKey cli_number(const char* name, const char* value, int* number, const char* what) { CliKey k{name, value, what}; k.number = number; return k; }
constexpr CliKey cli_call(const char* name, const char* value, void (*call)(const char*), const char* what) { CliKey k{name, value, what}; k.call = call; return k; }
// A key something else reads from the arguments (--debug-vars: debug/vars.h): known, with nothing to do here.
constexpr CliKey cli_seen(const char* name, const char* what) { return CliKey{name, nullptr, what}; }

enum CliResult {
    CLI_OK,       // every argument was a key of the table, each applied in the order given (a key given twice: the last stands)
    CLI_HELP,     // --help or -h: the usage went to stdout, nothing was applied after it
    CLI_ERROR,    // an argument the table does not know, a key without the value it takes or with one it does not take:
                  // the complaint and the usage went to stderr
};
// Reads argv[1..argc) by the table; the usage calls the binary by argv[0]'s last component.
CliResult cli_parse(int argc, char** argv, const CliKey* keys, int n_keys);
// The usage: one line per key.
void cli_usage(FILE* out, const CliKey* keys, int n_keys, const char* program);
