**English** | [Русский](README.ru.md)

# Android port (`android/`) — first PoC scaffold

The first proof-of-concept scaffold of the port on Android: an SDL2
android-project (Gradle wrapper 8.1.1, AGP 8.1.1) that builds the game's
default (v2) build into `libmain.so` and launches it from
`GameActivity`. This is a scaffold, not a finished port: the debug APK
builds and has been launched on BlueStacks (Pie64, Android 9, x86_64); it
has not been exercised on a physical device yet. The project's existing
keyboard input path has been checked there (the F1 options menu opens); the
SDL-gamepad path is carried over but not yet exercised on Android. Touch
controls, a launcher with SAF import, content pack / ROM selection and full
lifecycle handling do not exist yet (they are the next stage).

## Requirements

- **JDK 17** — AGP 8.1.1 does not work with newer JDKs (e.g. 27); point
  `JAVA_HOME` at a JDK 17.
- **Android SDK** with platform 34 and build-tools 34.0.0 (pinned in
  [app/build.gradle](app/build.gradle)); `ANDROID_HOME` /
  `ANDROID_SDK_ROOT` set.
- **NDK `27.2.12479018`** — exactly that version, pinned in
  [app/build.gradle](app/build.gradle).
- **CMake 3.22.1** (an SDK package; the CMake files ask for ≥ 3.18).
- SDL2 comes from the git submodule, so clone with
  `git submodule update --init --recursive` (submodule: SDL2
  `release-2.30.10`, in `app/jni/SDL`; declared in the root `.gitmodules`).

## Build

```sh
git submodule update --init --recursive   # once, at the repo root
cd android
./gradlew assembleDebug                   # Windows: gradlew.bat or .\gradlew.bat
```

The debug APK lands in `app/build/outputs/apk/debug/app-debug.apk`
(`android/app/build/outputs/apk/debug/` from the repo root). Install it
with `adb install -r` on an arm64 device or an x86_64 emulator such as
BlueStacks (ABIs: `arm64-v8a`, `x86_64`).

On BlueStacks, connect ADB to its emulator port (for example 5555 for
`Pie64`) and install. BlueStacks may pick the arm64 libraries of a universal
APK through ARM translation; force the native x86_64 libraries with:

```sh
adb push app/build/outputs/apk/debug/app-debug.apk /data/local/tmp/lv.apk
adb shell pm install -r --abi x86_64 /data/local/tmp/lv.apk
```

## Layout

```
android/
  build.gradle                        AGP 8.1.1
  gradle/wrapper/                     Gradle wrapper 8.1.1
  app/build.gradle                    org.lostvikings.port, minSdk 24, compile/target SDK 34, NDK 27.2.12479018, arm64-v8a + x86_64
  app/jni/CMakeLists.txt              pulls in the SDL2 submodule (shared) and src/
  app/jni/src/CMakeLists.txt          the game's sources -> target `main` (libmain.so)
  app/jni/SDL/                        SDL2 2.30.10 (git submodule)
  app/src/main/java/org/lostvikings/port/GameActivity.java
  app/src/main/assets/game/           ds_static.bin, exe_static.bin, vikings_keymap.cfg, v2_options.cfg (+ your DATA.DAT)
```

The game sources are the Makefile's game build (no m2c, no headless, no
verify layer, no keymap editor);
[../tests/test_android_sources.py](../tests/test_android_sources.py) checks
that the CMake source lists stay in sync with the Makefile's.

`GameActivity` (extends `org.libsdl.app.SDLActivity`) prepares the private
game directory before SDL starts: creates `filesDir/game`, always refreshes
`ds_static.bin` and `exe_static.bin` from assets, copies
`vikings_keymap.cfg`, `v2_options.cfg` and `DATA.DAT` when absent, sets
`TMPDIR`, then hands over to SDL. The game gets the same internal files
directory from `SDL_AndroidGetInternalStoragePath()` and `chdir`s into its
`game` subdirectory before the first relative open, so all files are found
in the private directory.

## Your DATA.DAT

`DATA.DAT` (levels, sprites, audio — Blizzard's copyrighted archive) is
**not in the repository** and git-ignored by [../android/.gitignore](../android/.gitignore);
the same goes for the console content pack (`content/`) and the sound module
ROMs (`roms/`) under assets. For the PoC, put your own `DATA.DAT` into
`app/src/main/assets/game/DATA.DAT` and rebuild — it is copied into the
private game directory on start. Without it the game shows a Toast and logs
a warning (logcat tag `LostVikingsPort`) and cannot start.

If you prefer not to rebuild: on a debug build you can copy the file into
the app's private directory by hand (e.g. `adb push` to `/data/local/tmp`,
then `adb shell run-as org.lostvikings.port cp /data/local/tmp/DATA.DAT
files/game/`). The assets route is the simple one.

## Current state

On BlueStacks (Pie64, Android 9, x86_64) the debug APK starts, renders the
game, activates the built-in Russian bank and opens the F1 options menu
from a keyboard key injected over ADB. The SDL-gamepad path is carried over
but has not been exercised on Android yet; on a physical device the APK has
not been run. The built-in Russian (F1 → LANGUAGE) and PC sound (OPL3) are
the defaults, with `language=ru`, `ui_lang=1`, `audio_buffer=1024`
pre-seeded in `v2_options.cfg`.

Missing (deliberately, for the first scaffold): touch controls, a launcher
with SAF import, content pack / ROM selection, real lifecycle handling.

Logs: the port's log lines are mirrored into logcat under the tag `V2`
(see below): `adb logcat -s V2`.

## Native changes the scaffold carries

- `src/sdl/v2_main.cpp` — `SDL_MAIN_HANDLED` is defined for non-Android
  only; on Android `main` takes the C linkage and the name `SDL_main`
  (SDLActivity's entry), and an early `chdir` into
  `SDL_AndroidGetInternalStoragePath()/game` runs before the first relative
  open.
- `src/sdl/debug/probes.cpp` — the Linux `perf_event` watchpoints are off
  on Android.
- `src/sdl/v2_gamestate.cpp` — backtrace diagnostics are off on Android:
  in NDK r27 those functions need API 33, the project builds at minSdk 24.
- `src/sdl/app/log.cpp` — `v2_log` / `v2_log_out` mirror into logcat under
  the tag `V2`.

## License

The port code is this project's work; the game and `DATA.DAT` are Blizzard's
and are not redistributed. The APK links the SDL2 submodule (zlib) and the
third-party cores the game build carries — xBRZ (GPL-3.0 with the MAME
exception), hqx (LGPL-2.1), SNES SPC (LGPL-2.1+), mt32emu (LGPL-2.1-or-later),
Nuked-SC55 (GPL-2.0-or-later) — so a binary built from this tree is
distributed under the GPL, as the desktop builds are (see
[../README.md](../README.md)).

## Next stage

A launcher with SAF import (pick `DATA.DAT` / content / ROMs without
assets and rebuilds), touch controls, and proper lifecycle handling.
