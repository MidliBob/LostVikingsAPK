// The command line read by a table of keys (src/sdl/app/cli.h).
#include "unit.h"
#include "app/cli.h"

namespace {
int g_calls = 0; const char* g_called_with = nullptr;
void on_call(const char* v) { g_calls++; g_called_with = v; }

struct Parsed { bool flag = false; const char* text = nullptr; int number = -1; CliResult result = CLI_OK; };
Parsed parse(std::initializer_list<const char*> args) {
    Parsed p;
    const CliKey keys[] = {
        cli_flag("--flag", &p.flag, "a flag"),
        cli_text("--text", "<t>", &p.text, "a text"),
        cli_number("--number", "<n>", &p.number, "a number"),
        cli_call("--call", "<v>", on_call, "a call"),
        cli_seen("--seen", "read elsewhere"),
    };
    char* argv[16]; int argc = 0;
    static char prog[] = "dir/prog";
    argv[argc++] = prog;
    for (const char* a : args) argv[argc++] = const_cast<char*>(a);
    g_calls = 0; g_called_with = nullptr;
    p.result = cli_parse(argc, argv, keys, 5);
    return p;
}
}

UNIT_TEST(cli_no_arguments) {
    const Parsed p = parse({});
    CHECK_EQ(p.result, CLI_OK);
    CHECK(!p.flag); CHECK(p.text == nullptr); CHECK_EQ(p.number, -1); CHECK_EQ(g_calls, 0);
}

UNIT_TEST(cli_every_kind_of_key) {
    const Parsed p = parse({"--flag", "--text=some words", "--number=42", "--call=x=y", "--seen"});
    CHECK_EQ(p.result, CLI_OK);
    CHECK(p.flag);
    CHECK_STR(p.text, "some words");
    CHECK_EQ(p.number, 42);
    CHECK_EQ(g_calls, 1);
    CHECK_STR(g_called_with, "x=y");          // the value is everything after the first `=`
}

UNIT_TEST(cli_the_last_of_a_key_given_twice_stands) {
    const Parsed p = parse({"--number=1", "--text=a", "--number=7", "--text=b"});
    CHECK_EQ(p.result, CLI_OK);
    CHECK_EQ(p.number, 7);
    CHECK_STR(p.text, "b");
}

UNIT_TEST(cli_an_empty_value_is_a_value) {
    const Parsed p = parse({"--text="});
    CHECK_EQ(p.result, CLI_OK);
    CHECK_STR(p.text, "");
}

UNIT_TEST(cli_a_number_is_read_as_atoi_reads_it) {
    CHECK_EQ(parse({"--number=12abc"}).number, 12);
    CHECK_EQ(parse({"--number=abc"}).number, 0);
    CHECK_EQ(parse({"--number=-3"}).number, -3);
}

UNIT_TEST(cli_what_is_refused) {
    CHECK_EQ(parse({"--nothing"}).result, CLI_ERROR);          // a key the table does not have
    CHECK_EQ(parse({"word"}).result, CLI_ERROR);               // no key at all
    CHECK_EQ(parse({"--text"}).result, CLI_ERROR);             // the value it takes is missing
    CHECK_EQ(parse({"--flag=1"}).result, CLI_ERROR);           // a value it does not take
    CHECK_EQ(parse({"--fla"}).result, CLI_ERROR);              // a key's beginning is not the key
    CHECK_EQ(parse({"--flagged"}).result, CLI_ERROR);
}

UNIT_TEST(cli_the_keys_before_a_refused_one_are_applied_and_none_after) {
    const Parsed p = parse({"--number=5", "--nothing", "--flag"});
    CHECK_EQ(p.result, CLI_ERROR);
    CHECK_EQ(p.number, 5);
    CHECK(!p.flag);
}

UNIT_TEST(cli_help) {
    CHECK_EQ(parse({"--help"}).result, CLI_HELP);
    CHECK_EQ(parse({"-h"}).result, CLI_HELP);
    const Parsed p = parse({"--flag", "--help", "--number=9"});
    CHECK_EQ(p.result, CLI_HELP);
    CHECK(p.flag);                 // what stood before it was applied,
    CHECK_EQ(p.number, -1);        // nothing after it
}
