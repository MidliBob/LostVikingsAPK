# Generated from the game (V2_ONLY, non-HEADLESS) build of the top-level Makefile.
# Keep in sync with CXX_SRCS/C_SRCS there; tests/test_android_sources.py checks it.
cmake_minimum_required(VERSION 3.18)

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)

set(V2_GAME_CXX_SOURCES
  src/sdl/v2_main.cpp
  src/sdl/render.cpp
  src/sdl/presenter.cpp
  src/sdl/frame_callback.cpp
  src/sdl/v2_render_funcs.cpp
  src/sdl/compose.cpp
  src/sdl/engine/engine.cpp
  src/sdl/engine/memory.cpp
  src/sdl/engine/host.cpp
  src/sdl/engine/resources.cpp
  src/sdl/engine/sound.cpp
  src/sdl/engine/startup.cpp
  src/sdl/engine/level.cpp
  src/sdl/engine/loop.cpp
  src/sdl/engine/input.cpp
  src/sdl/engine/camera.cpp
  src/sdl/engine/objects.cpp
  src/sdl/engine/vm_core.cpp
  src/sdl/engine/vm_ops.cpp
  src/sdl/engine/vm_ops_logic.cpp
  src/sdl/engine/vm_ops_compare.cpp
  src/sdl/engine/vm_ops_text.cpp
  src/sdl/engine/vm_ops_sound.cpp
  src/sdl/engine/vm_collision.cpp
  src/sdl/engine/vm_anim.cpp
  src/sdl/engine/video.cpp
  src/sdl/engine/palette.cpp
  src/sdl/engine/hud.cpp
  src/sdl/engine/text.cpp
  src/sdl/engine/ds_hash.cpp
  src/sdl/app/state_image.cpp
  src/sdl/app/ui_service.cpp
  src/sdl/app/locale.cpp
  src/sdl/app/parallax.cpp
  src/sdl/app/lvx.cpp
  src/sdl/app/cli.cpp
  src/sdl/app/log.cpp
  src/sdl/net/coop_engine.cpp
  src/sdl/net/wire.cpp
  src/sdl/debug/callcount.cpp
  src/sdl/debug/coverage.cpp
  src/sdl/debug/dumps.cpp
  src/sdl/debug/invariants.cpp
  src/sdl/debug/probes.cpp
  src/sdl/debug/probes_camera.cpp
  src/sdl/debug/probes_frame.cpp
  src/sdl/debug/probes_hud.cpp
  src/sdl/debug/probes_input.cpp
  src/sdl/debug/probes_ladder.cpp
  src/sdl/debug/probes_level.cpp
  src/sdl/debug/probes_load.cpp
  src/sdl/debug/probes_text.cpp
  src/sdl/debug/probes_video.cpp
  src/sdl/debug/probes_vik.cpp
  src/sdl/debug/probes_vm.cpp
  src/sdl/debug/vars.cpp
  src/sdl/debug/watch.cpp
  src/sdl/gen/exec_01c1.cpp
  src/sdl/gen/exec_01c2.cpp
  src/sdl/gen/exec_01c3.cpp
  src/sdl/gen/exec_01c4.cpp
  src/sdl/gen/exec_01c5.cpp
  src/sdl/gen/exec_01c6.cpp
  src/sdl/v2_hash_hot.cpp
  src/sdl/v2_input_recorder.cpp
  src/sdl/v2_native_opl.cpp
  src/sdl/v2_ail_interp.cpp
  src/sdl/v2_ail.cpp
  src/sdl/v2_ail_native.cpp
  src/sdl/v2_gamestate.cpp
  src/sdl/v2_assets.cpp
  src/sdl/v2_keymap.cpp
  src/sdl/v2_coop.cpp
  src/sdl/v2_net.cpp
  src/sdl/v2_ui.cpp
  src/sdl/v2_snes_sound.cpp
  src/sdl/third_party/snes_spc/Snes_Spc.cpp
  src/sdl/third_party/snes_spc/Spc_Cpu.cpp
  src/sdl/third_party/snes_spc/Spc_Dsp.cpp
  src/sdl/third_party/snes_spc/Spc_Filter.cpp
  src/sdl/v2_midi.cpp
  src/sdl/v2_sc55.cpp
  src/sdl/third_party/xbrz/xbrz.cpp
  src/sdl/v2_mt32.cpp
  src/sdl/third_party/mt32emu/Analog.cpp
  src/sdl/third_party/mt32emu/BReverbModel.cpp
  src/sdl/third_party/mt32emu/Display.cpp
  src/sdl/third_party/mt32emu/File.cpp
  src/sdl/third_party/mt32emu/FileStream.cpp
  src/sdl/third_party/mt32emu/LA32FloatWaveGenerator.cpp
  src/sdl/third_party/mt32emu/LA32Ramp.cpp
  src/sdl/third_party/mt32emu/LA32WaveGenerator.cpp
  src/sdl/third_party/mt32emu/MidiStreamParser.cpp
  src/sdl/third_party/mt32emu/Part.cpp
  src/sdl/third_party/mt32emu/Partial.cpp
  src/sdl/third_party/mt32emu/PartialManager.cpp
  src/sdl/third_party/mt32emu/Poly.cpp
  src/sdl/third_party/mt32emu/ROMInfo.cpp
  src/sdl/third_party/mt32emu/SampleRateConverter.cpp
  src/sdl/third_party/mt32emu/Synth.cpp
  src/sdl/third_party/mt32emu/Tables.cpp
  src/sdl/third_party/mt32emu/TVA.cpp
  src/sdl/third_party/mt32emu/TVF.cpp
  src/sdl/third_party/mt32emu/TVP.cpp
  src/sdl/third_party/mt32emu/VersionTagging.cpp
  src/sdl/third_party/mt32emu/sha1/sha1.cpp
  src/sdl/third_party/mt32emu/srchelper/InternalResampler.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/FIRResampler.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/IIR2xResampler.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/LinearResampler.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/ResamplerModel.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/SincResampler.cpp
  src/sdl/third_party/nuked_sc55/mcu.cpp
  src/sdl/third_party/nuked_sc55/mcu_opcodes.cpp
  src/sdl/third_party/nuked_sc55/mcu_interrupt.cpp
  src/sdl/third_party/nuked_sc55/mcu_timer.cpp
  src/sdl/third_party/nuked_sc55/pcm.cpp
  src/sdl/third_party/nuked_sc55/submcu.cpp
  src/sdl/third_party/nuked_sc55/lcd_stub.cpp
  src/sdl/audio_device.cpp
)

set(V2_GAME_C_SOURCES
  src/sdl/third_party/hqx/init.c
  src/sdl/third_party/hqx/hq2x.c
  src/sdl/third_party/hqx/hq3x.c
  src/sdl/third_party/hqx/hq4x.c
  src/adlmidi/src/chips/nuked/nukedopl3.c
)

set(V2_MT32_SOURCES
  src/sdl/v2_mt32.cpp
  src/sdl/third_party/mt32emu/Analog.cpp
  src/sdl/third_party/mt32emu/BReverbModel.cpp
  src/sdl/third_party/mt32emu/Display.cpp
  src/sdl/third_party/mt32emu/File.cpp
  src/sdl/third_party/mt32emu/FileStream.cpp
  src/sdl/third_party/mt32emu/LA32FloatWaveGenerator.cpp
  src/sdl/third_party/mt32emu/LA32Ramp.cpp
  src/sdl/third_party/mt32emu/LA32WaveGenerator.cpp
  src/sdl/third_party/mt32emu/MidiStreamParser.cpp
  src/sdl/third_party/mt32emu/Part.cpp
  src/sdl/third_party/mt32emu/Partial.cpp
  src/sdl/third_party/mt32emu/PartialManager.cpp
  src/sdl/third_party/mt32emu/Poly.cpp
  src/sdl/third_party/mt32emu/ROMInfo.cpp
  src/sdl/third_party/mt32emu/SampleRateConverter.cpp
  src/sdl/third_party/mt32emu/Synth.cpp
  src/sdl/third_party/mt32emu/Tables.cpp
  src/sdl/third_party/mt32emu/TVA.cpp
  src/sdl/third_party/mt32emu/TVF.cpp
  src/sdl/third_party/mt32emu/TVP.cpp
  src/sdl/third_party/mt32emu/VersionTagging.cpp
  src/sdl/third_party/mt32emu/sha1/sha1.cpp
  src/sdl/third_party/mt32emu/srchelper/InternalResampler.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/FIRResampler.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/IIR2xResampler.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/LinearResampler.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/ResamplerModel.cpp
  src/sdl/third_party/mt32emu/srchelper/srctools/src/SincResampler.cpp
)

set(V2_SC55_SOURCES
  src/sdl/third_party/nuked_sc55/mcu.cpp
  src/sdl/third_party/nuked_sc55/mcu_opcodes.cpp
  src/sdl/third_party/nuked_sc55/mcu_interrupt.cpp
  src/sdl/third_party/nuked_sc55/mcu_timer.cpp
  src/sdl/third_party/nuked_sc55/pcm.cpp
  src/sdl/third_party/nuked_sc55/submcu.cpp
  src/sdl/third_party/nuked_sc55/lcd_stub.cpp
)

foreach(var V2_GAME_CXX_SOURCES V2_GAME_C_SOURCES V2_MT32_SOURCES V2_SC55_SOURCES)
  list(TRANSFORM ${var} PREPEND "${REPO_ROOT}/")
endforeach()

add_library(main SHARED)
target_sources(main PRIVATE ${V2_GAME_CXX_SOURCES} ${V2_GAME_C_SOURCES})

target_include_directories(main PRIVATE
  "${REPO_ROOT}/src/runtime"
  "${REPO_ROOT}/src/rendering"
  "${REPO_ROOT}/src/sdl")

# The game build (the default build of the Makefile). The m2c translation,
# headless mode, the test/verification layer and the keymap editor stay out.
target_compile_definitions(main PRIVATE V2_RENDER_FROM_SHADOW V2_ONLY V2_GENCODE)

# -O2 everywhere: the generated executors and the emulated cores dominate the
# frame on a phone. (The Makefile adds debug symbols for desktop profiles; the
# Android build gets its debug information from the NDK configuration.)
target_compile_options(main PRIVATE -O2)

# Per-source flags the Makefile adds to these groups:
#   mt32emu: its two include roots and the internal resampler;
#   Nuked-SC55: the embedded core without its standalone front end.
set_source_files_properties(${V2_MT32_SOURCES} PROPERTIES
  INCLUDE_DIRECTORIES "${REPO_ROOT}/src/sdl/third_party/mt32emu;${REPO_ROOT}/src/sdl/third_party/mt32emu/srchelper/srctools/include"
  COMPILE_DEFINITIONS "MT32EMU_WITH_INTERNAL_RESAMPLER=1")
set_source_files_properties(${V2_SC55_SOURCES} PROPERTIES
  COMPILE_DEFINITIONS "NUKED_SC55_EMBEDDED=1")

target_link_libraries(main PRIVATE SDL2 SDL2main log m)
