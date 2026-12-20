// The keymap file (src/sdl/v2_keymap.h): <ACTION> <SDL_KEY> [key=0xVAL] [spec=0xOFF] a line.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>
#include "unit.h"
#include "v2_keymap.h"

namespace {
struct Entry { std::string action; SDL_Keycode key; uint16_t val, spec; };
std::vector<Entry> current() {
    size_t n = 0; const KeyMapEntry* e = v2_keymap_entries(&n);
    std::vector<Entry> out;
    for (size_t i = 0; i < n; i++) out.push_back({ e[i].action, e[i].sdl_key, e[i].key_val, e[i].spec_off });
    return out;
}
std::string temp_file(const char* text) {
    char path[] = "/tmp/lv_unit_keymap_XXXXXX";
    const int fd = mkstemp(path);
    if (fd < 0) return "";
    if (text) { const ssize_t w = write(fd, text, strlen(text)); (void)w; }
    close(fd);
    return path;
}
}

UNIT_TEST(keymap_the_defaults_answer_both_ways) {
    v2_keymap_load_defaults();
    const std::vector<Entry> all = current();
    CHECK(all.size() >= 10);
    for (const Entry& e : all) {
        // a key gives the action of its first binding, an action the key of its first binding
        const char* action = v2_keymap_sdl_to_action(e.key);
        CHECK(action != nullptr);
        if (!action) continue;
        size_t first_of_key = 0; while (all[first_of_key].key != e.key) first_of_key++;
        CHECK(all[first_of_key].action == action);
        size_t first_of_action = 0; while (all[first_of_action].action != e.action) first_of_action++;
        CHECK_EQ(v2_keymap_action_to_sdl(e.action.c_str()), all[first_of_action].key);
        uint16_t val = 0xFFFF, spec = 0xFFFF;
        CHECK(v2_keymap_lookup_sdl(e.key, &val, &spec));
        CHECK_EQ(val, all[first_of_key].val); CHECK_EQ(spec, all[first_of_key].spec);
    }
    CHECK(v2_keymap_sdl_to_action(SDLK_UNKNOWN) == nullptr);
    CHECK_EQ(v2_keymap_action_to_sdl("NO_SUCH_ACTION"), (SDL_Keycode)SDLK_UNKNOWN);
}

UNIT_TEST(keymap_a_file_written_is_the_file_read) {
    v2_keymap_load_defaults();
    const std::vector<Entry> before = current();
    const std::string path = temp_file(nullptr);
    CHECK(!path.empty());
    size_t n = 0; const KeyMapEntry* e = v2_keymap_entries(&n);
    CHECK(v2_keymap_save(path.c_str(), e, n));
    v2_keymap_load(path.c_str());
    const std::vector<Entry> after = current();
    CHECK_EQ(after.size(), before.size());
    for (size_t i = 0; i < before.size() && i < after.size(); i++) {
        CHECK(after[i].action == before[i].action); CHECK_EQ(after[i].key, before[i].key);
        CHECK_EQ(after[i].val, before[i].val); CHECK_EQ(after[i].spec, before[i].spec);
    }
    remove(path.c_str());
    v2_keymap_load_defaults();
}

UNIT_TEST(keymap_a_file_of_ones_own) {
    const std::string path = temp_file(
        "# a comment\n"
        "\n"
        "LEFT   a      key=0x200\n"
        "LEFT   LEFT   key=0x200\n"
        "FIRE   SPACE  key=0x8000 spec=0x39\n"
        "JUMP   x      key=0x4000\n");
    CHECK(!path.empty());
    v2_keymap_load(path.c_str());
    const std::vector<Entry> all = current();
    CHECK_EQ(all.size(), (size_t)4);
    uint16_t val = 0, spec = 0;
    CHECK(v2_keymap_lookup_sdl(SDLK_a, &val, &spec)); CHECK_EQ(val, (uint16_t)0x200); CHECK_EQ(spec, (uint16_t)0);
    CHECK(v2_keymap_lookup_sdl(SDLK_SPACE, &val, &spec)); CHECK_EQ(val, (uint16_t)0x8000); CHECK_EQ(spec, (uint16_t)0x39);
    CHECK(!v2_keymap_lookup_sdl(SDLK_RIGHT, &val, &spec));                 // the file replaces the defaults
    CHECK_STR(v2_keymap_sdl_to_action(SDLK_LEFT), "LEFT");
    CHECK_EQ(v2_keymap_action_to_sdl("LEFT"), (SDL_Keycode)SDLK_a);        // the first binding of the action
    CHECK_STR(v2_keymap_action_of_bit(0x4000), "JUMP");
    CHECK(v2_keymap_action_of_bit(0x8000) == nullptr);                     // FIRE carries a spec offset: no plain bit
    remove(path.c_str());
    v2_keymap_load_defaults();
}

UNIT_TEST(keymap_no_file_is_the_defaults) {
    v2_keymap_load_defaults();
    const std::vector<Entry> defaults = current();
    v2_keymap_load("/nonexistent/dir/keymap.cfg");
    CHECK_EQ(current().size(), defaults.size());
    v2_keymap_load(nullptr);
    CHECK_EQ(current().size(), defaults.size());
}
