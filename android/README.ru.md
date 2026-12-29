[English](README.md) | **Русский**

# Android-порт (`android/`) — первый каркас PoC

Первый proof-of-concept каркас порта на Android: android-project SDL2
(Gradle wrapper 8.1.1, AGP 8.1.1), который собирает игровую (v2) сборку в
`libmain.so` и запускает её из `GameActivity`. Это каркас, не готовый
порт: debug-APK собирается и запускался на BlueStacks (Pie64, Android 9,
x86_64); на физическом устройстве он ещё не проверялся. Штатный ввод с
клавиатуры там проверен (F1 открывает меню настроек); путь SDL-геймпадов
сохранён, но на Android ещё не проверялся. Тач-управления, лаунчера с
SAF-импортом, выбора content pack / ROM-ов и полноценной обработки
жизненного цикла пока нет — это следующий этап.

## Требования

- **JDK 17** — AGP 8.1.1 не работает с более новыми JDK (например, 27);
  укажите `JAVA_HOME` на JDK 17.
- **Android SDK** с platform 34 и build-tools 34.0.0 (закреплено в
  [app/build.gradle](app/build.gradle)); переменные `ANDROID_HOME` /
  `ANDROID_SDK_ROOT`.
- **NDK `27.2.12479018`** — ровно эта версия, закреплена в
  [app/build.gradle](app/build.gradle).
- **CMake 3.22.1** (пакет SDK; CMake-файлы просят ≥ 3.18).
- SDL2 приходит git-подмодулем, поэтому клонируйте с
  `git submodule update --init --recursive` (подмодуль: SDL2
  `release-2.30.10` в `app/jni/SDL`; секция в корневом `.gitmodules`).

## Сборка

```sh
git submodule update --init --recursive   # один раз, в корне репозитория
cd android
./gradlew assembleDebug                   # Windows: gradlew.bat или .\gradlew.bat
```

Debug APK лежит в `app/build/outputs/apk/debug/app-debug.apk`
(`android/app/build/outputs/apk/debug/` от корня репозитория). Ставьте его
командой `adb install -r` на arm64-устройство или x86_64-эмулятор вроде
BlueStacks (ABI: `arm64-v8a`, `x86_64`).

В BlueStacks подключитесь к порту ADB (например, 5555 у экземпляра
`Pie64`) и установите APK. Универсальный APK BlueStacks может поставить
как arm64 через ARM-трансляцию; чтобы принудительно использовать нативные
x86_64-библиотеки:

```sh
adb push app/build/outputs/apk/debug/app-debug.apk /data/local/tmp/lv.apk
adb shell pm install -r --abi x86_64 /data/local/tmp/lv.apk
```

## Структура

```
android/
  build.gradle                        AGP 8.1.1
  gradle/wrapper/                     Gradle wrapper 8.1.1
  app/build.gradle                    org.lostvikings.port, minSdk 24, compile/target SDK 34, NDK 27.2.12479018, arm64-v8a + x86_64
  app/jni/CMakeLists.txt              подключает подмодуль SDL2 (shared) и src/
  app/jni/src/CMakeLists.txt          исходники игры -> таргет `main` (libmain.so)
  app/jni/SDL/                        SDL2 2.30.10 (git-подмодуль)
  app/src/main/java/org/lostvikings/port/GameActivity.java
  app/src/main/assets/game/           ds_static.bin, exe_static.bin, vikings_keymap.cfg, v2_options.cfg (+ ваш DATA.DAT)
```

Игровые исходники — игровая сборка Makefile (без m2c, headless, слоя
verify и keymap editor);
[../tests/test_android_sources.py](../tests/test_android_sources.py)
проверяет, что списки исходников в CMake синхронны с Makefile.

`GameActivity` (наследник `org.libsdl.app.SDLActivity`) готовит приватный
игровой каталог до старта SDL: создаёт `filesDir/game`, всегда перезаписывает
`ds_static.bin` и `exe_static.bin` из assets, копирует при отсутствии
`vikings_keymap.cfg`, `v2_options.cfg` и `DATA.DAT`, выставляет `TMPDIR`,
затем передаёт ход SDL. Игра получает тот же внутренний каталог через
`SDL_AndroidGetInternalStoragePath()` и делает `chdir` в его подкаталог
`game` до первого относительного открытия, так что все файлы находятся в
приватном каталоге.

## Ваш DATA.DAT

`DATA.DAT` (уровни, спрайты, звук — архив Blizzard, защищён авторским
правом) **не входит в репозиторий** и игнорируется git'ом
([../android/.gitignore](../android/.gitignore)); то же для content pack
(`content/`) и ROM-ов звуковых модулей (`roms/`) в assets. Для PoC положите
свой `DATA.DAT` в `app/src/main/assets/game/DATA.DAT` и пересоберите — он
копируется в приватный игровой каталог при старте. Без него игра показывает
Toast и пишет предупреждение (logcat-тег `LostVikingsPort`) и не стартует.

Если не хочется пересобирать: debug-сборку можно наполнить приватный
каталог вручную (например, `adb push` в `/data/local/tmp`, затем
`adb shell run-as org.lostvikings.port cp /data/local/tmp/DATA.DAT
files/game/`). Путь через assets — простой.

## Текущее состояние

На BlueStacks (Pie64, Android 9, x86_64) debug-APK запускается, рисует
игру, включает встроенный русский банк и открывает F1-меню настроек по
клавиатурной клавише, переданной через ADB. Путь SDL-геймпадов сохранён,
но на Android ещё не проверялся; на физическом устройстве APK не
запускался. Встроенный русский (F1 → LANGUAGE) и звук PC (OPL3) —
значения по умолчанию, в `v2_options.cfg` заранее заданы `language=ru`,
`ui_lang=1`, `audio_buffer=1024`.

Чего пока нет (осознанно, для первого каркаса): тач-управления, лаунчера
с SAF-импортом, выбора content pack / ROM-ов, настоящей обработки
жизненного цикла.

Логи: строки лога порта зеркалируются в logcat под тегом `V2` (см. ниже):
`adb logcat -s V2`.

## Нативные правки, которые несёт каркас

- `src/sdl/v2_main.cpp` — `SDL_MAIN_HANDLED` определён только не для
  Android; на Android `main` получает C-линковку и имя `SDL_main` (вход
  SDLActivity), а ранний `chdir` в `SDL_AndroidGetInternalStoragePath()/game`
  выполняется до первого относительного открытия.
- `src/sdl/debug/probes.cpp` — watchpoints Linux `perf_event` на Android
  выключены.
- `src/sdl/v2_gamestate.cpp` — backtrace-диагностика на Android выключена:
  в NDK r27 эти функции требуют API 33, проект собирается под minSdk 24.
- `src/sdl/app/log.cpp` — `v2_log` / `v2_log_out` зеркалируются в logcat
  под тегом `V2`.

## Лицензия

Код порта — работа этого проекта; игра и `DATA.DAT` принадлежат Blizzard и
не распространяются. APK линкует подмодуль SDL2 (zlib) и сторонние ядра,
которые несёт игровая сборка, — xBRZ (GPL-3.0 с MAME exception), hqx
(LGPL-2.1), SNES SPC (LGPL-2.1+), mt32emu (LGPL-2.1-or-later), Nuked-SC55
(GPL-2.0-or-later), — поэтому бинарник, собранный из этого дерева,
распространяется под GPL, как и десктопные сборки (см.
[../README.ru.md](../README.ru.md)).

## Следующий этап

Лаунчер с SAF-импортом (выбор `DATA.DAT` / content / ROM-ов без assets и
пересборок), тач-управление и настоящая обработка жизненного цикла.
