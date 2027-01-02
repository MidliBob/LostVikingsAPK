**English** | [Русский](README.ru.md)

# Android port (`android/`) — PoC scaffold with a launcher and touch controls

Android port based on SDL2 2.30.10 (android-project, Gradle wrapper 8.1.1,
AGP 8.1.1): the game's (v2) build is compiled into `libmain.so`. The start
screen `LauncherActivity` shows the state of `DATA.DAT`, imports it through
SAF (no storage permissions, no APK rebuild) and launches `GameActivity`
with SDL. The game has an on-screen virtual gamepad and an on-screen
keyboard for the password.

The build has been exercised on BlueStacks (Android 9): the main test target
is the ARM instance `Pie64_1` (ADB port 5565), where both the 64-bit
(`primaryCpuAbi=arm64-v8a`) and the 32-bit (`primaryCpuAbi=armeabi-v7a`)
builds were checked; the x86_64 instance `Pie64` (ADB port 5555) has also
run the port. The user has tested the release build on physical devices —
Lenovo Idea Tab (`TB336FU`, Android 15), realme GT 7T (Android 17) and
BV8800 (Android 11). The built-in Russian bank and the F1 menu work;
content pack / ROM selection is still missing.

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
(`android/app/build/outputs/apk/debug/` from the repo root). A universal
`assembleDebug` run also copies it to `dist/android/LostVikings-debug.apk`
(the `copyDebugApkToDist` task in [app/build.gradle](app/build.gradle),
finalizing `assembleDebug`). The root `.gitignore` ignores `/dist/`, so test
APKs never go to git. The test copy may contain your `DATA.DAT` — do not
redistribute it.

By default the APK is universal: `armeabi-v7a`, `arm64-v8a` and `x86_64`
(SDL2 and `libmain.so` for each ABI). The Gradle property `abi` limits the
set of architectures (one ABI or a comma-separated list):

```sh
./gradlew -Pabi=armeabi-v7a assembleDebug   # 32-bit ARM only
```

The debug copy of a single-ABI build is named
`dist/android/LostVikings-debug-<abi>.apk` (for `armeabi-v7a` —
`LostVikings-debug-armeabi-v7a.apk`) so it does not replace the universal
`LostVikings-debug.apk`.

### Test release build

A build without the debug flag (`debuggable=false`; by default a universal
APK with three ABIs, the set is chosen with `-Pabi=...`):

```sh
cd android
./gradlew assembleRelease
```

It is produced unsigned: `app/build/outputs/apk/release/app-release-unsigned.apk`.
For local testing sign it with the debug key — the same key as the debug build,
so the APK installs over it without clearing data:

```sh
zipalign -f -p 4 app/build/outputs/apk/release/app-release-unsigned.apk \
  app/build/outputs/apk/release/app-release-aligned.apk
apksigner sign --ks "$HOME/.android/debug.keystore" --ks-key-alias androiddebugkey \
  --ks-pass pass:android --key-pass pass:android \
  --out ../dist/android/LostVikings-release-test.apk \
  app/build/outputs/apk/release/app-release-aligned.apk
apksigner verify --verbose ../dist/android/LostVikings-release-test.apk
```

The ready test APK is `dist/android/LostVikings-release-test.apk` (not in git).
This is a test signature with the debug key; distribution needs its own release
key.

### 32-bit ARM build (`armeabi-v7a`)

The target device is 32-bit ARM: Google W2 (Amlogic S4, 4× Cortex-A35,
Mali-G31, 1920×1080), whose system exposes only `armeabi-v7a` and `armeabi`.
The native part (SDL2 and `libmain.so`) builds for `armeabi-v7a` with the
same NDK and no source changes. Build and sign:

```sh
cd android
./gradlew -Pabi=armeabi-v7a assembleDebug     # dist/android/LostVikings-debug-armeabi-v7a.apk
./gradlew -Pabi=armeabi-v7a assembleRelease   # app/build/outputs/apk/release/app-release-unsigned.apk
zipalign -f -p 4 app/build/outputs/apk/release/app-release-unsigned.apk \
  app/build/outputs/apk/release/app-release-aligned.apk
apksigner sign --ks "$HOME/.android/debug.keystore" --ks-key-alias androiddebugkey \
  --ks-pass pass:android --key-pass pass:android \
  --out ../dist/android/LostVikings-release-armv7-test.apk \
  app/build/outputs/apk/release/app-release-aligned.apk
apksigner verify --verbose ../dist/android/LostVikings-release-armv7-test.apk
```

The APK contains only `lib/armeabi-v7a/libSDL2.so` and
`lib/armeabi-v7a/libmain.so` (ELF32, ARM) plus `DATA.DAT`. Gradle's `CXX5202`
warning about a 32-bit-only build for Google Play is expected: this is a
dedicated APK for that kind of device; the universal build carries the 64-bit
libraries too.

Checked on BlueStacks `Pie64_1` (its `abilist32` includes `armeabi-v7a`):
the debug and release builds installed with `primaryCpuAbi=armeabi-v7a`, and
the release APK has no `DEBUGGABLE` flag. The launcher starts and Continue
loads a saved game — including one written by the 64-bit build:
`V2-STATE: … 27 blocks incl. COOP`. In the 32-bit debug build the D-pad
moves the character, the F1 menu (MENU) and the on-screen keyboard (ABC)
work; Back pauses, Save writes the snapshot, Exit ends the process, and a
fresh launch with Continue loads the snapshot into a new process. In the
armv7 release: Continue loaded the save, Back paused, Save wrote 2,552,122
bytes and Continue resumed the game. The build has not been tried on the
physical W2 device yet.

### BlueStacks and ADB

The main test target is the ARM BlueStacks instance `Pie64_1`, ADB port
5565; the x86_64 instance `Pie64` is port 5555. Use the Android SDK adb, not
BlueStacks's `HD-Adb.exe`: their versions differ, and HD-Adb restarts the
SDK server.

```sh
adb connect 127.0.0.1:5565
adb -s 127.0.0.1:5565 install -r dist/android/LostVikings-debug.apk
adb -s 127.0.0.1:5565 shell dumpsys package org.lostvikings.port | grep primaryCpuAbi
```

A universal APK installs on `Pie64_1` as ARM64 (`primaryCpuAbi=arm64-v8a`),
while the dedicated `armeabi-v7a` APK installs as 32-bit ARM
(`primaryCpuAbi=armeabi-v7a`); on `Pie64` the universal one is x86_64.
BlueStacks may pick the arm64 libraries of a universal APK through ARM
translation; to force the native x86_64 libraries on `Pie64`:

```sh
adb -s 127.0.0.1:5555 push dist/android/LostVikings-debug.apk /data/local/tmp/lv.apk
adb -s 127.0.0.1:5555 shell pm install -r --abi x86_64 /data/local/tmp/lv.apk
```

## Layout

```
android/
  build.gradle                        AGP 8.1.1
  gradle/wrapper/                     Gradle wrapper 8.1.1
  app/build.gradle                    org.lostvikings.port, minSdk 24, compile/target SDK 34, NDK 27.2.12479018; default ABIs armeabi-v7a + arm64-v8a + x86_64, -Pabi=... narrows the list
  app/jni/CMakeLists.txt              pulls in the SDL2 submodule (shared) and src/
  app/jni/src/CMakeLists.txt          the game's sources -> target `main` (libmain.so)
  app/jni/SDL/                        SDL2 2.30.10 (git submodule)
  app/src/main/java/org/lostvikings/port/LauncherActivity.java
  app/src/main/java/org/lostvikings/port/GameActivity.java
  app/src/main/java/org/lostvikings/port/GameNative.java      JNI bridge for pause/save/exit
  app/src/main/res/values/strings.xml         Russian launcher strings (default)
  app/src/main/res/values-en/strings.xml      English launcher strings
  app/src/main/res/mipmap-*/ic_launcher.png   app icon (from ico.webp, 5 densities)
  app/src/main/res/mipmap-*/ic_launcher_background.png  adaptive-icon background (logo in the safe zone)
  app/src/main/res/mipmap-anydpi-v26/ic_launcher.xml    adaptive icon for Android 8+
  app/src/main/res/drawable-nodpi/launcher_background.png  launcher backdrop (the supplied screenshot, dimmed in the UI)
  app/src/main/assets/game/           ds_static.bin, exe_static.bin, vikings_keymap.cfg, v2_options.cfg (+ your DATA.DAT)
```

The game sources are the Makefile's game build (no m2c, no headless, no
verify layer, no keymap editor);
[../tests/test_android_sources.py](../tests/test_android_sources.py) checks
that the CMake source lists stay in sync with the Makefile's.

`LauncherActivity` is the only MAIN/LAUNCHER entry point (exported);
`GameActivity` is `exported=false` and is started only by the launcher. The
launcher's default strings are Russian (the port targets the game's built-in
Russian language); an English device locale gets `values-en`.

The app icon is built from `ico.webp`: the logo sits on a dark blue square,
with legacy PNGs for five densities (`mipmap-*/ic_launcher.png`) and an
adaptive icon for Android 8+ (`mipmap-*/ic_launcher_background.png` with the
logo in the safe zone, transparent foreground). The launcher backdrop is the
supplied screenshot (`drawable-nodpi/launcher_background.png`), drawn by an
`ImageView` with `FIT_CENTER` and dimmed with a translucent scrim so the
buttons and text stay readable.

`GameActivity` (extends `org.libsdl.app.SDLActivity`) prepares the private
game directory before SDL starts: creates `filesDir/game`, always refreshes
`ds_static.bin` and `exe_static.bin` from assets, copies
`vikings_keymap.cfg`, `v2_options.cfg` and `DATA.DAT` when absent, sets
`TMPDIR`, then hands over to SDL. The game gets the same internal files
directory from `SDL_AndroidGetInternalStoragePath()` and `chdir`s into its
`game` subdirectory before the first relative open, so all files are found
in the private directory. A `DATA.DAT` imported through SAF is already in
that directory and is not overwritten by assets.

## DATA.DAT

`DATA.DAT` (levels, sprites, audio — Blizzard's copyrighted archive) is
**not in the repository** and git-ignored by [../android/.gitignore](../android/.gitignore);
the same goes for the console content pack (`content/`) and the sound module
ROMs (`roms/`) under assets.

Ways to install it:

1. **In the launcher on the device (the normal route).** The "Choose
   DATA.DAT…" button opens the system file picker (`ACTION_OPEN_DOCUMENT`,
   SAF); storage permissions are not needed. The chosen file is copied into
   the private `filesDir/game/DATA.DAT` through a temporary file in the same
   directory and replaced by a rename. On an error the previous `DATA.DAT`
   stays intact and the temporary file is removed. After the import the
   status shows the size and "Play" becomes available. The file survives
   restarts and APK updates.
2. **In a test build.** Put your `DATA.DAT` into
   `app/src/main/assets/game/DATA.DAT` and rebuild: it is bundled into the
   test APK (never into git) and extracted into the private directory on the
   first launch. Handy for local runs; for a device install use the launcher
   import.

Without `DATA.DAT` the "Play" button is disabled; `GameActivity` logs a
warning to logcat (tag `LostVikingsPort`) and does not start the game.

## Pause, continue and saving

The system Back button (and the app going to the background) stops the game:
the game thread parks at a frame boundary (a save-safe point) or inside a
blocking loop (F1 menu, password entry, inventory, transition), the presenter
stops drawing, the sound is paused and held keys/touches are dropped. On Back
the `LauncherActivity` opens over the game in the same task with these buttons:

- **Continue** — returns to the live game process (the same state and frame)
  or, when there is no live game, loads the saved snapshot;
- **Save** — writes a state snapshot on the game thread to
  `filesDir/game/v2_android_save.state` through a temporary file. It is enabled
  only when the game is parked at a frame boundary. If the pause happened in a
  blocking loop (the F1 menu is open, password entry, inventory), the button is
  disabled with an explanation: press Continue and pause on the game screen;
- **Exit** — ends the game and the app completely (the process closes; the next
  launch starts from a fresh process).

Play is disabled while a session is active; after an exit it starts a new game
and leaves the saved snapshot alone. When a snapshot exists, the next launch
says "A saved game exists…" and Continue loads it (through `V2_LOAD_STATE`
before the game thread starts). The system Back button on the pause screen acts
as Continue.

The native bridge is `GameNative.java` (JNI in `libmain.so`): `pauseGame`,
`resumeGame`, `isGameActive`, `isGamePaused`, `isGamePausedSafe`, `saveGame`,
`exitGame`. `GameActivity` is `singleTop`; `KeyEvent.KEYCODE_BACK` is
intercepted in `dispatchKeyEvent` before `SDLSurface` (otherwise SDL consumes it
as a game key). `LauncherActivity` and `GameActivity` live in one task; while
paused, `GameActivity` stays below the launcher.

## Touch controls

The overlay is drawn by `src/sdl/presenter.cpp` over the frame with
`SDL_Renderer` in window coordinates. It is always on on Android; desktop
builds compile the same code but do not show it. At 100 % the buttons sit in
the side bars of the 4:3 picture and do not cover the playfield on a wide
screen; a larger scale can reach into the picture.

Layout: the D-pad is bottom-left with LB/RB directly above it; A/B/X/Y are
bottom-right with YES/NO directly above them; the top-right block
(START/SELECT and MENU/ABC) is rectangular and as tall as the action
buttons. The D-pad's outer corners are cut (the inner corners stay square),
the other buttons are rounded; the on-screen keyboard panel stays
rectangular, its keys are rounded.

| Button | What it sends |
| --- | --- |
| D-pad | left `0x200`, right `0x100`, up `0x800`, down `0x400` |
| A | action `0x8000` (SPACE/RETURN in the keymap) |
| B | second action `0x4000` (D) |
| X | use/talk `0x80` (S) |
| Y | item `0x40` (E) |
| LB / RB | previous / next viking `0x20` / `0x10` |
| START | pause `0x1000` (ESC) |
| SELECT | inventory/switch `0x2000` (TAB) |
| MENU | the F1 key — the options menu |
| YES / NO | the Y / N keys (spec bytes `0x9181` / `0x919D`) for dialogs |
| ABC | open the on-screen keyboard |

**F1 menu.** The MENU button sends F1. While the menu is open, the D-pad
and A/B act as arrows, Enter and Escape; the other buttons are ignored. The
menu can also be opened by the physical F1 key or gamepad R3 — the inputs
held by fingers are dropped then, so nothing sticks under the menu.

**On-screen keyboard.** ABC opens a panel with digits, letters A–Z, DEL,
ENTER and CLOSE; the gamepad buttons are hidden while it is open. Its keys
send SDL keyboard events through the same handler as a physical keyboard
(keymap, menu, the INT9 password channel), so the password is typed into
the DOS screen. The system IME is not used. Holding menu or keyboard buttons
does not auto-repeat — tap again.

Every finger is tracked by `fingerId`; held bits and keys are reference
counted, so several fingers on one button and sliding between buttons leave
no stuck presses. Action buttons go through `v2_presenter_apply_action` —
the gamepad's route (input recording, lockstep, tap edge, held word).
Synthetic keys go through the shared keyboard handler; in record mode they
are logged by `v2_input_record_synthetic_key` just like live keys.

**Scale.** The launcher has a "Touch control scale" slider — 75–200 % in 5 %
steps (100 % by default). The value is stored in
`filesDir/game/touch_scale.cfg`; `presenter.cpp` rereads the file every
0.5 s (`V2-TOUCH: scale …` in logcat), so it also applies to an already
running process when you return from the launcher. The sizes and offsets of
all on-screen buttons and keys scale. On a high-resolution phone 150–200 %
is convenient; on a 16:9 screen at 200 % the buttons cover part of the 4:3
picture.

## Current state

Checked on BlueStacks `Pie64_1` (ARM mode, Android 9, 1920×1080) with the
final debug build:

- the launcher starts and shows the `DATA.DAT` status (after a clean install
  — "bundled in the APK…"); "Play" starts the game;
- SAF import: choosing `DATA.DAT` from Downloads shows the Toast "DATA.DAT
  imported (1.6 MB)" and the status "DATA.DAT found: 1.6 MB";
- touch controls: MENU opens the F1 menu, the D-pad moves the cursor, B
  closes it; the D-pad and A send action bits (confirmed by a debug-build
  log), YES/NO send y/n, ABC opens and closes the keyboard, its letters and
  ENTER/CLOSE work;
- the new layout and button shapes have been checked on screenshots; the
  scale slider: 150 % and 200 % apply on the fly (`V2-TOUCH: scale
  1.50/2.00`), the value survives a return to the launcher; at 200 % the
  layout and keyboard fit and MENU/B and ABC/CLOSE work;
- the built-in Russian bank is active and the F1 menu also opens from a
  physical keyboard key;
- the app icon from `ico.webp` appears on the BlueStacks home screen without
  clipping the logo, and the launcher backdrop from the supplied screenshot
  shows behind the controls;
- the universal release build without debug (three ABIs, 126,384,033 bytes,
  test-signed with the debug key, `zipalign`/v2+v3 OK) installed over the
  debug build without clearing data as `arm64-v8a`, loaded the saved game,
  paused on Back and resumed the game;
- the 32-bit ARM build (`armeabi-v7a`, ELF32 ARM; that ABI alone in the APK):
  debug (43,442,645 bytes) and release (39,433,871 bytes) installed with
  `primaryCpuAbi=armeabi-v7a`; the release has no `DEBUGGABLE` flag. The debug
  build passed the launcher, loading a save written by the 64-bit build, the
  D-pad, F1 menu, ABC, pause, save, exit and reload in a new process; the
  release passed loading the save, pause, save and resume;
- pause/continue/save/exit: system Back parks the game
  (`V2-APP: game paused (frame boundary)`) and opens the launcher with active
  Continue/Save/Exit; Continue returned to the same process without a restart;
  Save wrote a 2,529,130-byte snapshot (`V2-STATE: saved`); Exit ended the
  process; a fresh launch and Continue loaded the snapshot (`27 blocks incl.
  COOP`). Back with the F1 menu open paused in a blocking loop, Save was
  disabled and Continue returned to the game.

The user has tested the release build without debug on three physical
devices — Lenovo Idea Tab (`TB336FU`, Android 15), realme GT 7T (Android 17)
and BV8800 (Android 11): it works, with no remarks or bugs. The 32-bit build
has not been tried on the physical Google W2 device yet.

Playing through levels with touch only and entering a password on the
on-screen keyboard have not been exercised yet. The x86_64 instance `Pie64`
ran the port in the previous build; the final build was not re-checked
there. The APK has not run on a physical device; the SDL-gamepad path has
not been exercised on Android yet.

Logs: the port's log lines are mirrored into logcat under the tag `V2`:
`adb logcat -s V2`.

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
- `src/sdl/presenter.cpp` — the on-screen buttons (SDL_Renderer over the
  frame, the `app/ui_text.h` font), button shapes through cached RGBA
  textures (rounded corners and the D-pad's cut outer corners), reading
  `touch_scale.cfg`, `SDL_FINGERDOWN/MOTION/UP` handling by `fingerId`, and
  the shared `v2_presenter_key_event` / `v2_presenter_apply_action` for
  physical input and touch. On Android the synthetic mouse events from
  touches are disabled (`SDL_HINT_TOUCH_MOUSE_EVENTS`).
- `src/sdl/v2_input_recorder.h` / `.cpp` — `v2_input_record_synthetic_key`:
  records the on-screen keyboard's synthetic keys in `RECORD` mode.
- `src/sdl/v2_main.cpp` (+ `v2_main.h`), `engine/loop.cpp`,
  `app/ui_service.cpp`, `presenter.cpp`, `audio_device.*` — pause gates at the
  frame boundary, in blocking loops and the F1 menu; snapshot saving on the
  game thread; audio pause; the `GameNative` JNI bridge.

## License

The port code is this project's work; the game and `DATA.DAT` are Blizzard's
and are not redistributed. The APK links the SDL2 submodule (zlib) and the
third-party cores the game build carries — xBRZ (GPL-3.0 with the MAME
exception), hqx (LGPL-2.1), SNES SPC (LGPL-2.1+), mt32emu (LGPL-2.1-or-later),
Nuked-SC55 (GPL-2.0-or-later) — so a binary built from this tree is
distributed under the GPL, as the desktop builds are (see
[../README.md](../README.md)).

## Next stage

- content pack (`content/`) and ROM (`roms/`) selection through SAF in the
  launcher;
- lifecycle: audio focus, texture recreation on
  `SDL_RENDER_DEVICE_RESET`, clean exit without `_exit`;
- auto-repeat for held on-screen menu and keyboard buttons;
- checking on a physical device and the final build on the x86_64 instance.
