// cli.cpp — the command line read by a table of keys (app/cli.h): one table per binary names every key it takes,
// where the key's value goes and what it is for; an argument outside the table is an error, not something to pass
// over in silence, and --help prints the table.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "app/cli.h"

void cli_usage(FILE* out, const CliKey* keys, int n_keys, const char* program) {
    fprintf(out, "Usage: %s [key ...]\n", program);
    for (int k = 0; k < n_keys; k++) {
        char head[64];
        snprintf(head, sizeof head, "%s%s%s", keys[k].name, keys[k].value ? "=" : "", keys[k].value ? keys[k].value : "");
        fprintf(out, "  %-26s %s\n", head, keys[k].what);
    }
    fprintf(out, "  %-26s %s\n", "--help", "this list");
}

CliResult cli_parse(int argc, char** argv, const CliKey* keys, int n_keys) {
    const char* program = (argc > 0 && argv[0]) ? argv[0] : "vikings";
    for (const char* p = program; *p; p++) if ((*p == '/' || *p == '\\') && p[1]) program = p + 1;
    for (int i = 1; i < argc; i++) {
        const char* arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            cli_usage(stdout, keys, n_keys, program);
            return CLI_HELP;
        }
        const size_t len = strcspn(arg, "=");            // the name's length: up to the first `=`, or the whole argument
        const bool has_value = arg[len] == '=';
        const CliKey* key = nullptr;
        for (int k = 0; k < n_keys && !key; k++)
            if (strlen(keys[k].name) == len && strncmp(keys[k].name, arg, len) == 0) key = &keys[k];
        if (!key) {
            fprintf(stderr, "%s: unknown argument %s\n", program, arg);
        } else if (key->value && !has_value) {
            fprintf(stderr, "%s: %s takes a value: %s=%s\n", program, key->name, key->name, key->value);
            key = nullptr;
        } else if (!key->value && has_value) {
            fprintf(stderr, "%s: %s takes no value\n", program, key->name);
            key = nullptr;
        }
        if (!key) {
            cli_usage(stderr, keys, n_keys, program);
            return CLI_ERROR;
        }
        const char* value = has_value ? arg + len + 1 : nullptr;
        if (key->flag) *key->flag = true;
        if (key->text) *key->text = value;
        if (key->number) *key->number = atoi(value);
        if (key->call) key->call(value);
    }
    return CLI_OK;
}
