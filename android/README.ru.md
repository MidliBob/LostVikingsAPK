[English](README.md) | **Русский**

# Android-порт (`android/`) — PoC-каркас с лаунчером и тач-управлением

Android-порт на базе SDL2 2.30.10 (android-project, Gradle wrapper 8.1.1,
AGP 8.1.1): игровая (v2) сборка собирается в `libmain.so`. Стартовый экран
`LauncherActivity` показывает состояние `DATA.DAT`, импортирует его через
SAF (без разрешений на хранилище и пересборки APK) и запускает
`GameActivity` с SDL. В игре есть экранный виртуальный геймпад и экранная
клавиатура для пароля.

Сборка проверялась на BlueStacks (Android 9): основная площадка —
ARM-экземпляр `Pie64_1` (ADB-порт 5565), где проверены и 64-битная
(`primaryCpuAbi=arm64-v8a`), и 32-битная (`primaryCpuAbi=armeabi-v7a`)
сборки; на x86_64-экземпляре `Pie64` (ADB-порт 5555) порт также
запускался. Release-сборка проверена пользователем на физических
устройствах Lenovo Idea Tab (`TB336FU`, Android 15), realme GT 7T
(Android 17) и BV8800 (Android 11). Встроенный русский и F1-меню
работают; выбора content pack / ROM-ов пока нет.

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
(`android/app/build/outputs/apk/debug/` от корня репозитория). Универсальная
сборка `assembleDebug` дополнительно копирует его в
`dist/android/LostVikings-debug.apk` (задача `copyDebugApkToDist` в
[app/build.gradle](app/build.gradle), финализатор `assembleDebug`). Корневой
`.gitignore` игнорирует `/dist/`, поэтому тестовые APK не попадают в git.
В тестовой копии может лежать ваш `DATA.DAT` — не распространяйте её.

По умолчанию APK универсальный: в нём `armeabi-v7a`, `arm64-v8a` и
`x86_64` (SDL2 и `libmain.so` для каждой ABI). Свойство Gradle `abi`
ограничивает набор архитектур (одна ABI или список через запятую):

```sh
./gradlew -Pabi=armeabi-v7a assembleDebug   # только 32-битный ARM
```

Debug-копия сборки с одной ABI называется
`dist/android/LostVikings-debug-<abi>.apk` (для `armeabi-v7a` —
`LostVikings-debug-armeabi-v7a.apk`), чтобы не заменять универсальную
`LostVikings-debug.apk`.

### Тестовая release-сборка

Сборка без отладочного режима (`debuggable=false`; по умолчанию
универсальный APK для трёх ABI, набор ABI задаёт `-Pabi=...`):

```sh
cd android
./gradlew assembleRelease
```

Она получается неподписанной: `app/build/outputs/apk/release/app-release-unsigned.apk`.
Для локального теста подпишите её отладочным ключом — это тот же ключ, что у
debug-сборки, поэтому APK ставится поверх неё без удаления данных:

```sh
zipalign -f -p 4 app/build/outputs/apk/release/app-release-unsigned.apk \
  app/build/outputs/apk/release/app-release-aligned.apk
apksigner sign --ks "$HOME/.android/debug.keystore" --ks-key-alias androiddebugkey \
  --ks-pass pass:android --key-pass pass:android \
  --out ../dist/android/LostVikings-release-test.apk \
  app/build/outputs/apk/release/app-release-aligned.apk
apksigner verify --verbose ../dist/android/LostVikings-release-test.apk
```

Готовый тестовый APK лежит в `dist/android/LostVikings-release-test.apk` (в git
не входит). Это тестовая подпись debug-ключом: для распространения нужен
собственный release-ключ.

### 32-битная ARM-сборка (`armeabi-v7a`)

Целевое устройство — 32-битный ARM: Google W2 (Amlogic S4, 4× Cortex-A35,
Mali-G31, 1920×1080), в системе доступны только `armeabi-v7a` и `armeabi`.
Нативная часть (SDL2 и `libmain.so`) собирается под `armeabi-v7a` тем же
NDK без правок кода. Сборка и подпись:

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

APK содержит только `lib/armeabi-v7a/libSDL2.so` и
`lib/armeabi-v7a/libmain.so` (ELF32, ARM) и `DATA.DAT`. Предупреждение
Gradle `CXX5202` о 32-битной сборке для Google Play ожидаемо: это отдельный
APK для такого устройства; универсальная сборка содержит и 64-битные
библиотеки.

Проверено на BlueStacks `Pie64_1` (у экземпляра `abilist32` включает
`armeabi-v7a`): debug- и release-сборки установились с
`primaryCpuAbi=armeabi-v7a`; release-APK — без `DEBUGGABLE`. Лаунчер
запускается, «Продолжить» загружает сохранение (в том числе записанное
64-битной сборкой): `V2-STATE: … 27 blocks incl. COOP`. В 32-битном debug
работают D-pad (персонаж двигается), F1-меню (MENU) и экранная клавиатура
(ABC); Back ставит паузу, «Сохранить» пишет снимок, «Выход» завершает
процесс, а после нового запуска «Продолжить» загружает снимок в новом
процессе. В release-armv7: «Продолжить» загрузило сохранение, Back —
пауза, «Сохранить» — 2 552 122 байт, «Продолжить» — игра возобновлена.
На физическом устройстве W2 сборка ещё не проверялась.

### BlueStacks и ADB

Основная тестовая площадка — ARM-версия BlueStacks `Pie64_1`, её ADB-порт
5565; x86_64-экземпляр `Pie64` — порт 5555. Подключайтесь adb из Android
SDK, а не `HD-Adb.exe` из BlueStacks: их версии расходятся, и HD-Adb
перезапускает сервер SDK.

```sh
adb connect 127.0.0.1:5565
adb -s 127.0.0.1:5565 install -r dist/android/LostVikings-debug.apk
adb -s 127.0.0.1:5565 shell dumpsys package org.lostvikings.port | grep primaryCpuAbi
```

Универсальный APK на `Pie64_1` установится как ARM64
(`primaryCpuAbi=arm64-v8a`), а отдельный APK `armeabi-v7a` — как 32-битный
ARM (`primaryCpuAbi=armeabi-v7a`); на `Pie64` универсальный — x86_64.
Универсальный APK BlueStacks может поставить как arm64 через
ARM-трансляцию; чтобы принудительно использовать нативные x86_64-библиотеки
на `Pie64`:

```sh
adb -s 127.0.0.1:5555 push dist/android/LostVikings-debug.apk /data/local/tmp/lv.apk
adb -s 127.0.0.1:5555 shell pm install -r --abi x86_64 /data/local/tmp/lv.apk
```

## Структура

```
android/
  build.gradle                        AGP 8.1.1
  gradle/wrapper/                     Gradle wrapper 8.1.1
  app/build.gradle                    org.lostvikings.port, minSdk 24, compile/target SDK 34, NDK 27.2.12479018; ABI по умолчанию armeabi-v7a + arm64-v8a + x86_64, -Pabi=... сужает список
  app/jni/CMakeLists.txt              подключает подмодуль SDL2 (shared) и src/
  app/jni/src/CMakeLists.txt          исходники игры -> таргет `main` (libmain.so)
  app/jni/SDL/                        SDL2 2.30.10 (git-подмодуль)
  app/src/main/java/org/lostvikings/port/LauncherActivity.java
  app/src/main/java/org/lostvikings/port/GameActivity.java
  app/src/main/java/org/lostvikings/port/GameNative.java      JNI-мост паузы/сохранения/выхода
  app/src/main/res/values/strings.xml         русские строки лаунчера (по умолчанию)
  app/src/main/res/values-en/strings.xml      английские строки лаунчера
  app/src/main/res/mipmap-*/ic_launcher.png   иконка приложения (из ico.webp, 5 плотностей)
  app/src/main/res/mipmap-*/ic_launcher_background.png  фон adaptive-иконки (логотип в безопасной зоне)
  app/src/main/res/mipmap-anydpi-v26/ic_launcher.xml    adaptive-icon для Android 8+
  app/src/main/res/drawable-nodpi/launcher_background.png  фон лаунчера (присланный скриншот, затемняется в UI)
  app/src/main/assets/game/           ds_static.bin, exe_static.bin, vikings_keymap.cfg, v2_options.cfg (+ ваш DATA.DAT)
```

Игровые исходники — игровая сборка Makefile (без m2c, headless, слоя
verify и keymap editor);
[../tests/test_android_sources.py](../tests/test_android_sources.py)
проверяет, что списки исходников в CMake синхронны с Makefile.

`LauncherActivity` — единственная MAIN/LAUNCHER-точка входа (exported);
`GameActivity` — `exported=false` и запускается только лаунчером. Строки
лаунчера по умолчанию русские (порт ориентирован на встроенный русский
язык игры), для английской локали устройства есть `values-en`.

Иконка приложения собрана из `ico.webp`: логотип вписан в квадрат на тёмно-синем
фоне, для пяти плотностей есть legacy-PNG (`mipmap-*/ic_launcher.png`) и
adaptive-иконка для Android 8+ (фон `mipmap-*/ic_launcher_background.png` с
логотипом в безопасной зоне, foreground прозрачный). Фон лаунчера — присланный
скриншот (`drawable-nodpi/launcher_background.png`), рисуется `ImageView` с
`FIT_CENTER` и затемняется полупрозрачной подложкой, чтобы кнопки и текст
оставались читаемыми.

`GameActivity` (наследник `org.libsdl.app.SDLActivity`) готовит приватный
игровой каталог до старта SDL: создаёт `filesDir/game`, всегда перезаписывает
`ds_static.bin` и `exe_static.bin` из assets, копирует при отсутствии
`vikings_keymap.cfg`, `v2_options.cfg` и `DATA.DAT`, выставляет `TMPDIR`,
затем передаёт ход SDL. Игра получает тот же внутренний каталог через
`SDL_AndroidGetInternalStoragePath()` и делает `chdir` в его подкаталог
`game` до первого относительного открытия, так что все файлы находятся в
приватном каталоге. Импортированный через SAF `DATA.DAT` уже лежит в этом
каталоге и ассетами не перезаписывается.

## DATA.DAT

`DATA.DAT` (уровни, спрайты, звук — архив Blizzard, защищён авторским
правом) **не входит в репозиторий** и игнорируется git'ом
([../android/.gitignore](../android/.gitignore)); то же для content pack
(`content/`) и ROM-ов звуковых модулей (`roms/`) в assets.

Способы установки:

1. **В лаунчере на устройстве (обычный путь).** Кнопка «Выбрать DATA.DAT…»
   открывает системный выбор файлов (`ACTION_OPEN_DOCUMENT`, SAF); разрешения
   на хранилище не нужны. Выбранный файл копируется в приватный
   `filesDir/game/DATA.DAT` через временный файл в той же папке с заменой
   переименованием. При ошибке прежний `DATA.DAT` остаётся целым, временный
   файл удаляется. После импорта статус показывает размер, кнопка «Играть»
   активна. Файл переживает перезапуск и обновление APK.
2. **В тестовой сборке.** Положите свой `DATA.DAT` в
   `app/src/main/assets/game/DATA.DAT` и пересоберите APK: он попадёт в
   тестовый APK (но не в git) и будет извлечён в приватный каталог при первом
   запуске. Удобно для локальных прогонов; для установки на устройство
   используйте импорт через лаунчер.

Без `DATA.DAT` кнопка «Играть» недоступна; `GameActivity` пишет
предупреждение в logcat (тег `LostVikingsPort`) и не запускает игру.

## Пауза, продолжение и сохранение

Системная кнопка «Назад» (а также уход приложения в фон) останавливает игру:
игровой поток паркуется на границе кадра (безопасная точка для снимка) или
внутри блокирующего цикла (F1-меню, ввод пароля, инвентарь, переход),
презентер перестаёт рисовать, звук ставится на паузу, удерживаемые
клавиши и касания сбрасываются. По «Назад» поверх игры в той же задаче
открывается `LauncherActivity` с кнопками:

- **Продолжить** — возвращает в живой процесс игры (то же состояние и кадр)
  или, если активной игры нет, загружает сохранённый снимок;
- **Сохранить** — пишет снимок состояния на игровом потоке в
  `filesDir/game/v2_android_save.state` через временный файл. Доступна только
  когда игра стоит на границе кадра. Если пауза пришлась на блокирующий цикл
  (открытое F1-меню, ввод пароля, инвентарь), кнопка неактивна с пояснением:
  нажмите «Продолжить» и поставьте паузу на игровом экране;
- **Выход** — завершает игру и приложение целиком (процесс закрывается;
  следующий запуск — с чистого процесса).

«Играть» при активной сессии заблокирована; после выхода она начинает новую
игру и не трогает сохранение. Если сохранение есть, при следующем запуске
лаунчер пишет «Есть сохранённая игра…», и «Продолжить» загружает снимок
(через `V2_LOAD_STATE` до старта игрового потока). Системная кнопка «Назад» на
экране паузы работает как «Продолжить».

Нативный мост — `GameNative.java` (JNI в `libmain.so`): `pauseGame`,
`resumeGame`, `isGameActive`, `isGamePaused`, `isGamePausedSafe`, `saveGame`,
`exitGame`. `GameActivity` — `singleTop`; `KeyEvent.KEYCODE_BACK`
перехватывается в `dispatchKeyEvent` до `SDLSurface` (иначе SDL съедает его как
игровую клавишу). `LauncherActivity` и `GameActivity` живут в одной задаче; на
время паузы `GameActivity` остаётся под лаунчером.

## Экранное управление

Оверлей рисует `src/sdl/presenter.cpp` поверх кадра средствами
`SDL_Renderer` в координатах окна. На Android он включён всегда; настольные
сборки компилируют тот же код, но не показывают его. При масштабе 100 %
кнопки стоят в боковых полях 4:3-картинки и не закрывают игровое поле на
широком экране; при увеличении масштаба они могут заходить на картинку.

Компоновка: слева внизу крестовина, прямо над ней LB/RB; справа внизу
A/B/X/Y, прямо над ними YES/NO; верхний правый блок (START/SELECT и
MENU/ABC) — прямоугольные кнопки, по высоте равные кнопкам действий.
У крестовины срезаны внешние углы каждой кнопки (внутренние остаются
прямыми), остальные кнопки скруглены; панель экранной клавиатуры остаётся
прямоугольной, её клавиши скруглены.

| Кнопка | Что отправляет |
| --- | --- |
| D-pad | влево `0x200`, вправо `0x100`, вверх `0x800`, вниз `0x400` |
| A | действие `0x8000` (SPACE/RETURN в keymap) |
| B | второе действие `0x4000` (D) |
| X | использование/разговор `0x80` (S) |
| Y | предмет `0x40` (E) |
| LB / RB | предыдущий / следующий викинг `0x20` / `0x10` |
| START | пауза `0x1000` (ESC) |
| SELECT | инвентарь/переключение `0x2000` (TAB) |
| MENU | клавиша F1 — меню настроек |
| YES / NO | клавиши Y / N (spec-байты `0x9181` / `0x919D`) для диалогов |
| ABC | открыть экранную клавиатуру |

**F1-меню.** Кнопка MENU шлёт F1. Пока меню открыто, D-pad и A/B работают
как стрелки, Enter и Escape; остальные кнопки игнорируются. Меню можно
открыть и физической клавишей F1 или кнопкой R3 геймпада — удерживаемые
пальцами действия при этом снимаются, чтобы ничего не залипло под меню.

**Экранная клавиатура.** ABC открывает панель с цифрами, буквами A–Z, DEL,
ENTER и CLOSE; на время её работы кнопки геймпада скрыты. Клавиши шлют
SDL-события клавиатуры через тот же обработчик, что и физическая
клавиатура (keymap, меню, INT9-канал пароля), поэтому пароль вводится в
DOS-экран игры. Системный IME не используется. Удержание кнопок меню и
экранной клавиатуры не автоповторяет ввод — нажимайте повторно.

Каждый палец ведётся по `fingerId`; удержание бита или клавиши считается по
ссылкам, поэтому несколько пальцев на одной кнопке и скольжение между
кнопками не оставляют залипших нажатий. Кнопки действий идут через
`v2_presenter_apply_action` — тот же путь, что у геймпада (запись ввода,
lockstep, фронт нажатия и удерживаемое слово). Синтетические клавиши
проходят через общий обработчик клавиатуры; в режиме записи они
записываются тем же `v2_input_record_synthetic_key`, что и живые клавиши.

**Масштаб.** В лаунчере есть ползунок «Масштаб сенсорного управления» —
75–200 % с шагом 5 % (по умолчанию 100 %). Значение сохраняется в
`filesDir/game/touch_scale.cfg`; `presenter.cpp` перечитывает файл раз в
0,5 с (`V2-TOUCH: scale …` в logcat), поэтому оно применяется и к уже
запущенному процессу после возврата из лаунчера. Масштабируются размеры и
отступы всех экранных кнопок и клавиш. На телефоне с высоким разрешением
удобно 150–200 %; на 16:9-экране при 200 % кнопки закрывают часть
4:3-картинки.

## Текущее состояние

На BlueStacks `Pie64_1` (ARM-режим, Android 9, 1920×1080) проверено на
финальной debug-сборке:

- лаунчер запускается, показывает статус `DATA.DAT` (после чистой установки
  — «встроен в APK…»), кнопка «Играть» запускает игру;
- SAF-импорт: выбор `DATA.DAT` из «Загрузок» даёт Toast «DATA.DAT
  импортирован (1,6 МБ)» и статус «DATA.DAT найден: 1,6 МБ»;
- экранное управление: MENU открывает F1-меню, D-pad двигает курсор, B
  закрывает; D-pad и A передают биты действий (подтверждено логом
  отладочной сборки), YES/NO шлют y/n, ABC открывает и закрывает
  клавиатуру, буквы и ENTER/CLOSE работают;
- новая компоновка и формы кнопок проверены на скриншотах; ползунок
  масштаба: 150 % и 200 % применяются на лету (`V2-TOUCH: scale
  1.50/2.00`), значение сохраняется при возврате в лаунчер; на 200 %
  компоновка и клавиатура помещаются, MENU/B и ABC/CLOSE работают;
- в игре включается встроенный русский банк, F1-меню открывается и с
  физической клавиатуры;
- иконка приложения из `ico.webp` видна на главном экране BlueStacks без
  обрезки логотипа, фон лаунчера из присланного скриншота отображается под
  элементами управления;
- release-сборка без debug (универсальная, три ABI, 126 384 033 байт,
  подписана тестовым debug-ключом, `zipalign`/v2+v3 OK): установилась поверх
  debug-сборки без удаления данных как `arm64-v8a`, загрузила сохранение,
  поставила паузу по Back и возобновила игру;
- 32-битная ARM-сборка (`armeabi-v7a`, ELF32 ARM; в APK только эта ABI):
  debug (43 442 645 байт) и release (39 433 871 байт) установились с
  `primaryCpuAbi=armeabi-v7a`; release — без `DEBUGGABLE`. На debug
  проверены лаунчер, загрузка сохранения с 64-битной сборки, D-pad,
  F1-меню, ABC, пауза, сохранение, выход и повторная загрузка в новом
  процессе; в release — загрузка сохранения, пауза, сохранение и
  возобновление;
- пауза/продолжение/сохранение/выход: системный Back паркует игру
  (`V2-APP: game paused (frame boundary)`) и открывает лаунчер с активными
  «Продолжить»/«Сохранить»/«Выход»; «Продолжить» вернуло тот же процесс без
  перезапуска; «Сохранить» записало снимок 2 529 130 байт (`V2-STATE: saved`);
  «Выход» завершил процесс; новый запуск и «Продолжить» загрузили снимок
  (`27 blocks incl. COOP`). Back при открытом F1-меню дал паузу в блокирующем
  цикле, «Сохранить» была неактивна, «Продолжить» вернуло игру.

Release-сборка без debug проверена пользователем на трёх физических
устройствах: Lenovo Idea Tab (`TB336FU`, Android 15), realme GT 7T
(Android 17) и BV8800 (Android 11). Игра работает, замечаний и багов нет.
32-битная сборка для Google W2 на физическом устройстве ещё не проверялась.

Полноценное прохождение уровней одним тачем и ввод пароля экранной
клавиатурой пока не проверялись. На x86_64-экземпляре `Pie64` порт
запускался в предыдущей сборке; финальная сборка там не перепроверялась.
На физическом устройстве APK не запускался; путь SDL-геймпадов на Android
ещё не проверялся.

Логи: строки лога порта зеркалируются в logcat под тегом `V2`:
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
- `src/sdl/presenter.cpp` — экранные кнопки (SDL_Renderer поверх кадра,
  шрифт из `app/ui_text.h`), формы кнопок через кэшируемые RGBA-текстуры
  (скругление и срез внешних углов крестовины), чтение `touch_scale.cfg`,
  обработка `SDL_FINGERDOWN/MOTION/UP` по `fingerId`, общие
  `v2_presenter_key_event` и `v2_presenter_apply_action` для физического
  ввода и тача. На Android отключены синтетические мышиные события от
  касаний (`SDL_HINT_TOUCH_MOUSE_EVENTS`).
- `src/sdl/v2_input_recorder.h` / `.cpp` — `v2_input_record_synthetic_key`:
  запись синтетических клавиш экранной клавиатуры в `RECORD`-режиме.
- `src/sdl/v2_main.cpp` (+ `v2_main.h`), `engine/loop.cpp`,
  `app/ui_service.cpp`, `presenter.cpp`, `audio_device.*` — гейты паузы на
  границе кадра, в блокирующих циклах и меню F1; сохранение снимка на игровом
  потоке; остановка звука на паузе; JNI `GameNative`.

## Лицензия

Код порта — работа этого проекта; игра и `DATA.DAT` принадлежат Blizzard и
не распространяются. APK линкует подмодуль SDL2 (zlib) и сторонние ядра,
которые несёт игровая сборка, — xBRZ (GPL-3.0 с MAME exception), hqx
(LGPL-2.1), SNES SPC (LGPL-2.1+), mt32emu (LGPL-2.1-or-later), Nuked-SC55
(GPL-2.0-or-later), — поэтому бинарник, собранный из этого дерева,
распространяется под GPL, как и десктопные сборки (см.
[../README.ru.md](../README.ru.md)).

## Следующий этап

- выбор content pack (`content/`) и ROM-ов (`roms/`) через SAF в лаунчере;
- жизненный цикл: аудиофокус, пересоздание текстур при
  `SDL_RENDER_DEVICE_RESET`, корректный выход без `_exit`;
- автоповтор удержания для экранных кнопок меню и клавиатуры;
- проверка на физическом устройстве и на x86_64-экземпляре финальной сборки.
