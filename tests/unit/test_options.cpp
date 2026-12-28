// The options file's lines (src/sdl/v2_ui.h): `key = value` applied to v2_options; the numbers are the file's own.
#include <cstring>
#include "unit.h"
#include "v2_ui.h"

UNIT_TEST(options_the_values_of_the_file) {
    v2_options_apply_line("smooth=2\n");        CHECK(v2_options.smooth.load() == Smooth::On);
    v2_options_apply_line("smooth = 0\n");      CHECK(v2_options.smooth.load() == Smooth::None);
    v2_options_apply_line("  filter=3\n");      CHECK(v2_options.filter.load() == Filter::Xbrz);
    v2_options_apply_line("filter=5\n");        CHECK(v2_options.filter.load() == Filter::None);
    v2_options_apply_line("border=1\n");        CHECK(v2_options.border.load() == Border::Glow);
    v2_options_apply_line("wide=2\n");          CHECK(v2_options.wide.load() == Wide::W16x9);
    v2_options_apply_line("pacing=1\n");        CHECK(v2_options.pacing.load() == Pacing::Vrr);
    v2_options_apply_line("sound=3\n");         CHECK(v2_options.sound_mode.load() == SoundMode::Mt32);
    v2_options_apply_line("motion=0\n");        CHECK(v2_options.motion.load() == Motion::Original);
    v2_options_apply_line("camera=0\n");        CHECK(v2_options.camera.load() == Camera::Original);
    v2_options_apply_line("parallax=0\n");      CHECK(!v2_options.parallax.load());
    v2_options_apply_line("parallax=7\n");      CHECK(v2_options.parallax.load());          // a switch: anything but 0 is on
    v2_options_apply_line("music_volume=40\n"); CHECK_EQ(v2_options.music_volume.load(), 40);
    v2_options_apply_line("audio_buffer=1024\n"); CHECK_EQ(v2_options.audio_buffer.load(), 1024);
}

UNIT_TEST(options_a_value_out_of_range_gives_the_default) {
    v2_options_apply_line("smooth=3\n");        CHECK(v2_options.smooth.load() == Smooth::Auto);
    v2_options_apply_line("smooth=-1\n");       CHECK(v2_options.smooth.load() == Smooth::Auto);
    v2_options_apply_line("filter=6\n");        CHECK(v2_options.filter.load() == Filter::Sharp);
    v2_options_apply_line("border=2\n");        CHECK(v2_options.border.load() == Border::Black);
    v2_options_apply_line("wide=3\n");          CHECK(v2_options.wide.load() == Wide::Off);
    v2_options_apply_line("pacing=2\n");        CHECK(v2_options.pacing.load() == Pacing::Vsync);
    v2_options_apply_line("sound=4\n");         CHECK(v2_options.sound_mode.load() == SoundMode::Pc);
    v2_options_apply_line("motion=2\n");        CHECK(v2_options.motion.load() == Motion::Exact);
    v2_options_apply_line("camera=9\n");        CHECK(v2_options.camera.load() == Camera::Smooth);
    v2_options_apply_line("music_volume=101\n"); CHECK_EQ(v2_options.music_volume.load(), 100);
    v2_options_apply_line("sfx_volume=-5\n");   CHECK_EQ(v2_options.sfx_volume.load(), 100);
    v2_options_apply_line("audio_buffer=300\n"); CHECK_EQ(v2_options.audio_buffer.load(), 512);
}

UNIT_TEST(options_the_key_of_an_older_file) {
    v2_options_apply_line("sound=0\n");
    v2_options_apply_line("snes_sound=0\n");    CHECK(v2_options.sound_mode.load() == SoundMode::Pc);     // 0 changes nothing
    v2_options_apply_line("snes_sound=1\n");    CHECK(v2_options.sound_mode.load() == SoundMode::Snes);
    v2_options_apply_line("sound=0\n");
}

UNIT_TEST(options_the_texts) {
    v2_options_apply_line("language=de\n");                 CHECK_STR(v2_options_lang_code, "de");
    v2_options_apply_line("language = zh-TW\n");            CHECK_STR(v2_options_lang_code, "zh-TW");
    v2_options_apply_line("sc55_roms=/some/dir\n");         CHECK_STR(v2_options_sc55_roms, "/some/dir");
    v2_options_apply_line("mt32_roms = roms/mt32\n");       CHECK_STR(v2_options_mt32_roms, "roms/mt32");
    v2_options_apply_line("language=en\n");
    v2_options_sc55_roms[0] = 0; v2_options_mt32_roms[0] = 0;
}

UNIT_TEST(options_what_is_passed_over) {
    v2_options_apply_line("wide=1\n");
    v2_options_apply_line("# wide=2\n");            // a comment
    v2_options_apply_line("no_such_option=5\n");
    v2_options_apply_line("wide\n");                // no value
    v2_options_apply_line("\n");
    v2_options_apply_line("square_pixels=1\n");     // an option that is gone
    CHECK(v2_options.wide.load() == Wide::W16x10);
    v2_options_apply_line("wide=0\n");
}

UNIT_TEST(options_a_step_goes_around) {
    CHECK(v2_option_step(Smooth::None, 1, 3) == Smooth::Auto);
    CHECK(v2_option_step(Smooth::On, 1, 3) == Smooth::None);
    CHECK(v2_option_step(Smooth::None, -1, 3) == Smooth::On);
    CHECK(v2_option_step(SoundMode::Mt32, 1, 4) == SoundMode::Pc);
    CHECK(v2_option_step(Border::Black, -1, 2) == Border::Glow);
}

UNIT_TEST(options_the_ui_language) {
    v2_options_apply_line("ui_lang=1\n");          CHECK_EQ((int)v2_options.ui_language.load(), 1);
    v2_options_apply_line("ui_lang=0\n");          CHECK_EQ((int)v2_options.ui_language.load(), 0);
    v2_options_apply_line("ui_lang = 1\n");        CHECK_EQ((int)v2_options.ui_language.load(), 1);
    v2_options_apply_line("ui_lang=7\n");          CHECK_EQ((int)v2_options.ui_language.load(), 0);   // out of range: EN
    v2_options_apply_line("ui_lang=-1\n");         CHECK_EQ((int)v2_options.ui_language.load(), 0);
    v2_options_apply_line("ui_lang=0\n");
}

UNIT_TEST(options_the_ui_language_is_not_the_sim_string) {
    v2_options_apply_line("ui_lang=0\n");
    char sim[128];
    v2_options_sim_string(sim, sizeof sim);        // ui_lang is not part of the simulation's options
    CHECK(!strstr(sim, "ui_lang"));
    CHECK(!strstr(sim, "ui_language"));
    v2_options_sim_apply("snes_balance=1 ui_lang=1");   // a sim string carries no ui_lang: sim_apply ignores it
    CHECK_EQ((int)v2_options.ui_language.load(), 0);    // ... the overlay's language stayed EN
    CHECK(v2_options.snes_balance.load());               // the sim string's own option did apply
    v2_options_apply_line("snes_balance=0\n");          // restore what the test touched
    v2_options_apply_line("ui_lang=0\n");
}
