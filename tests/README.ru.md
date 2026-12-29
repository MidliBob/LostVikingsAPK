[English](README.md) | **Русский**

# HEADLESS-инфраструктура тестирования

Автоматическая проверка корректности для v2-порта Lost Vikings через headless-сборку
(без дисплея), которая запускает orig (источник истины) и v2 (зеркало) параллельно,
ловит расхождения и дампит буферы как PPM-изображения.

См. также: `../HEADLESS_MODE_ANALYSIS.md` — архитектурный анализ + обоснование дизайна.

---

## Быстрый старт

```bash
# 1. Build the headless test-mode binary (no SDL display / MIDI; `make` alone is the game)
TEST=1 HEADLESS=1 RELEASE=1 make -j$(nproc)
# → produces vikings_headless (~8.6MB)

# 2. Run smoke test (1 sec, basic sanity)
./tests/smoke.sh
# → PASS: smoke test ...  OR  FAIL: divergence detected (dump path printed)

# 3. Record a curated scenario (test mode, needs DATA.DAT) — see SCENARIOS.md
TEST=1 make -j$(nproc)
./tests/record.sh level0_walk     # play, then quit (Alt+X). Writes replays/level0_walk.inp

# 4. Run all curated scenarios under headless verify
./tests/scenarios.sh
# → PASS/FAIL per replay file

# 4b. Golden end-state channel (direction V, phase-D oracle)
# Every scenarios.sh run also dumps the FINAL shadow-DS named-field snapshot
# (V2_GOLDEN_DUMP → v2_gs_dump_text at the max-frames exit) and compares it
# against tests/golden_states/<name>.txt when that file exists — a mismatch
# is a FAIL with an inline diff head. The catalog is the state oracle that
# survives the verify-scaffolding teardown: "replay N to its frame budget →
# end state == golden".
GOLDEN=update ./tests/scenarios.sh   # (re)take the catalog from a green run
./tests/scenarios.sh                 # normal runs now also check golden

# If DATA.DAT differs from the reference only in SETUP audio settings, each
# scenario first verifies the supplied archive in lockstep. A separate replay
# uses a temporary, checksum-verified reference-settings copy for the existing
# golden comparison. The supplied file is never modified. GOLDEN=update
# requires the exact reference archive; other variants are not normalized.
# The reference replay runs in a temporary working directory, with the keymap,
# options and static images linked from the project root. Other relative files
# are not mirrored; custom configurations relying on them require separate
# validation. The variant's final state is not compared with a variant golden.

# 4c. Teleport save/load (direction V step 2, phase-D tooling)
# Any headless run can snapshot the FULL v2 world at its clean exit:
V2_SAVE_STATE=/tmp/state.bin ./vikings_headless --replay-input=... --max-frames=...
# The game build loads it before the first frame (game thread parked):
V2_LOAD_STATE=/tmp/state.bin ./vikings          # play on from that point
# With BOTH env vars set, the game saves back immediately after loading —
# the file pair must be byte-identical (load/save roundtrip channel; the
# DS block passes through the phase-D serializer in both directions, so
# every save AND load re-proves the typed model).
# v1 limits: AIL/audio state is not captured; input latches reset on load.

# 4d. Run random fuzz (100 seeds, ~10 min)
./tests/fuzz_harness.sh 100

# 5. Run coverage-guided fuzz (long-running, finds rare paths)
python3 tests/fuzz_coverage.py 10000 5000
```

---

## Как это работает

**Настройка**: тестовый режим запускает orig m2c VM и зеркало v2 параллельно на
общем shadow DS, а инфраструктура verify сравнивает каждое состояние-переход.

**Headless-сборка**: пропускает SDL display + audio (использует dummy drivers SDL).
adlmidi исключается из линковки (stub). Ввод берётся из файла replay
(покадровый, детерминированный). Игровая логика + render + verify работают как
в тестовом режиме.

**Обнаружение расхождений**: 6 механизмов verify ловят любое несоответствие
orig↔v2:
- PSNAP — состояние DS на 22 фазовых границах (350+ адресов наблюдения)
- A2 render — пиксельное сравнение orig drawBuffer с `frame.render_buf` движка
- Audit — порядок событий SFX/music
- Audio symmetry — синхронизация таблицы слотов DS
- Game-loop verify — полное сравнение DS + 7 сегментов
- Trace compare — по каждому opcode (PC, аккумулятор, хэши)

**При первом расхождении**: дампит оба render-буфера как PPM, дампы DS bin,
текст diff, context.txt → код выхода 1.

---

## Скрипты

| Скрипт | Назначение | Время | Когда |
|--------|---------|---------|------|
| `twin_check.sh` | Запущенная игра — это её состояние и её движок: второй движок процесса, получив то, что первый получил от host, стоит там, где стоит первый. `V2_TWIN=1` создаёт этот второй движок — состояние, сегменты уровня, кадр, страницы, shadow VGA, звуковой драйвер и слова ко-op-игроков свои — и запускает игру на нём тоже: вход, и после каждого игрового кадра тот же кадр, клавиши и другие pads других игроков из ленты ответов игры (`src/sdl/engine/host.h`), ничего не публикует, драйвер на безмолвном чипе. `canon`: каждый replay из `tests/replays` — два сравниваются на входе и после каждого кадра (DS, сегменты уровня, shadow VGA и DAC, полоса HUD, слова страниц, кэш тембров, собственные слова движков), и DS-хэш игры при каждой публикации — тот, который replay даёт без twin. `coop`: трёхигровые replay из `tests/coop`, тем же способом. `poke`: один бит DS twin переворачивается (`V2_TWIN_POKE`), и запуск должен закончиться с его названием. | ~8 мин | После изменений того, что кадр читает или записывает вне состояния и движка, функций host, звукового моста |
| `smoke.sh` | Быстрая проверка (пустой ввод, 200 кадров) | ~1 сек | Каждый коммит |
| `scenarios.sh` | Перебирает все `replays/*.inp`, pass/fail для каждого | ~10 сек × N replays | Каждый PR |
| `judge_alive.sh` | Канонический судья всё ещё судит. (1) Сколько он сравнил: строка `JUDGE-COUNTS` — число на каждый из 32 сенсоров: функции `src/sdl/verify/`, вызываемые в точках наблюдения движка (`src/sdl/engine/watch.h`) — для двух чистых запусков (цепочка заголовка, уровень, сыгранный вручную) против `tests/judge_counts.txt`; сенсор, который изменение кода отсоединило, снижает своё число, пока каждый replay остаётся зелёным. (2) Найденное расхождение всё ещё завершает запуск: один бит, посаженный в DS зеркала (`V2_JUDGE_FAULT=<frame>:<hex address>`), должен завершить запуск с кодом расхождения через сенсор, наблюдающий этот байт — фазовые снимки, DS-хэш opcode-трассы (также на кадре 3000 сыгранного уровня), звуковые слоты, инвариант ролей страниц и, посаженный сразу после mirror's sub_15546 (`@15546`), сравнение слов столкновений и полное сравнение DS после игрового цикла; посаженный в полосы байтов спрайта, который вот-вот нарисуют (`@strips`), сравнение потока спрайтов. `JUDGE_ALIVE=update` перезаписывает числа (только эталонный архив) | ~1.5 мин | После изменений слоя verify или мест, которые его вызывают (CI, с replay) |
| `ailnat_selftest.sh` | Звуковой движок игры — C-порт DOS-драйвера — против собственного кода драйвера в интерпретаторе, функция за функцией: `V2_AILNAT_SELFTEST=1` на каноническом бинарном файле проверяет каждую перенесённую функцию со случайными входами через оба на идентичном образе данных (регистры, OPL-записи, весь образ); число кейсов удерживается (3168). Проверки относятся только к тестовой сборке (`v2_ail_native_selftest.inc`) | ~5 сек | После изменений `v2_ail_native.cpp` |
| `fuzz_harness.sh [N=100]` | N сеансов со случайным seed | ~30 сек × N | Ночью |
| `fuzz_coverage.py [iter=10000]` | Мутации с управлением покрытием, на B5 | Часы | Еженедельно |
| `quit_chain_check.sh` | Выход в DOS в игровой сборке выполняет оригинальную цепочку loc_10e35: два канонических replay (F10 заголовка, "End game" запроса), [92FF]/[9300] образа состояния при выходе | ~20 сек | После изменений путей выхода |
| `camera_scene_check.sh` | Собственная камера presenter (CAMERA SMOOTH) ведёт и удерживает только в интерактивной игре: два канонических replay в игровой сборке с `V2_CAMERA_TRACE` — цепочка attract (нет композиции с presentation-камерой, отличной от логической, прокрученный демо-уровень) и уровень, сыгранный вручную (ведение живо) | ~20 сек | После изменений камеры presenter или правила сцены |
| `stale_flip_check.sh` | Flip, показанный поздно, — это flip таким, каким он был захвачен. Игровой поток публикует снимок при каждом page flip и продолжает работать, presenter компонирует снимки в своё время: композиция читает свой снимок и ничего из текущего состояния игры. `V2_STALE_PASS=1` компонирует каждый flip ещё раз на следующем после него flip и сравнивает два кадра индекс за индексом (`V2-STALE-DIFF` для отличающегося, `V2-STALE` — количество) — канонический replay через последнюю сцену интро (800 записей на страницу), интерлюдия Prehistoria и заголовок с языком, переключённым через `V2_TEST_LANGUAGE`, и два загруженных демо-уровня; content-сценам нужен `content/` | ~2 мин | После изменений снимка, проходов или списков страниц |
| `tsan_check.sh` | Три потока игры — игра, presenter, audio callback — не делят ни одного слова без замка, атома или копии, переданной со снимком: сборка ThreadSanitizer (`TSAN=1 make` → `vikings_tsan`) на каноническом replay, затем на заголовке content pack со скриптовым контроллером (`V2_UI_PAD_SCRIPT`) в меню опций и языком, переключённым на ходу, затем на первых 1500 кадрах канонического replay с миром MT-32 (`sound=3`), который audio-поток строит при первой музыке из DS игры, пока игровой поток продолжает записывать в него (ROM не нужен: без неё экземпляр работает без звука) — без отчёта; вторая сцена требует `content/` | ~3 мин | После изменений того, чем делят потоки |
| `blocking_loop_check.sh` | Меню, оставленное в покое, ждёт. Блокирующие циклы оригинала крутятся, пока что-то не ответит, и ничего не считают — inventory (sub_11ba5) и Yes/No-запрос уровня (sub_1041c): в игровой сборке, первый уровень, TAB или ESC на кадре 3800 и ничего после, строки `LOOPTICK` из `V2_DRAIN_LOG` говорят, что цикл всё ещё крутится через 10400 кадров, когда его завершает кадровый бюджет запуска | ~30 сек | После изменений блокирующих циклов `engine/loop.cpp` |
| `sound_keys_check.sh` | Звуковые горячие клавиши оригинала работают в игре: ALT+S выключает и включает эффекты, ALT+M — музыку (XOR low byte ds:0304h и ds:0302h из sub_108c8). В игровой сборке, первый уровень, ALT удерживается и S или M нажимается на один кадр: запуск достигает последнего кадра и конечное состояние (`V2_GOLDEN_DUMP`) имеет mute word нажатой клавиши равным 1, другой равным 0. (XOR зеркала ушёл за state carrier, и проверка кадра завершила игру.) И клавиша, удержанная вниз: игра очищает байт клавиши после переключения, и keyboard interrupt снова ставит его только при следующем make code — S, удержанный 40 кадров, переключается один раз, с двумя typematic repeats (`KR`) три раза, и S вниз до ALT переключается один раз, когда приходит ALT. (Клавиатура порта заполняла байт из состояния клавиши перед каждым чтением: удержанная клавиша переключалась на каждом кадре.) Каноническая сторона тех же клавиш — replay `synth_sound_keys` и `synth_sound_keys_held` | ~30 сек | После изменений `v2_audio_tick_108c8`, байтов клавиатуры (`render.cpp`) или аксессоров carrier |
| `state_image_check.sh` | Образ состояния (`src/sdl/app/state_image.cpp`: файл debug SAVE, образ lockstep, слоты rewind) — функция мира и мира целиком. `twice`: канонический replay до последнего кадра дважды — записи страниц не содержат ничего там, где не стоит поле, и два образа — одинаковые байты. `fresh` и `content`: debug SAVE на UI-тике, затем новый процесс из этого состояния (`V2_LOAD_STATE`) — его первые два кадра — два кадра сохраняющего после сохранения, DS на каждом flip и пиксели (полоса HUD и слой parallax не были в образе). `sound`: первый уровень content pack с PC-звуком и с SNES-звуковым миром — один образ игры, кроме собственных блоков PC-драйвера (SNES-мир читал свои чанки через reader игры, чей поток и ring попали в FS-сегмент игры). `content` и `sound` требуют `content/` | ~1 мин | После изменений образа состояния, того, что порт хранит рядом с DS, или readers чанков |
| `bundle_dir_check.sh` | Игра находит то, что поставляет с собой, откуда бы её ни запустили: каталог бандла (бинарный файл — копия —, `DATA.DAT`, `ds_static.bin`, `exe_static.bin`) и игра, запущенная из другого пустого каталога, выполняет свои кадры; бандл без `ds_static.bin` или без `exe_static.bin` немедленно завершается со статусом 1 и называет файл. (Два образа искали только в рабочем каталоге, и игра без них продолжала с пустым сегментом данных.) | ~15 сек | После изменений запуска или места, где ищется файл |
| `snes_sfx_map_check.sh` | `tools/assets/snes_sfx_map.json` — карта эффектов PC → SNES, которую несёт content pack, — это то, что выводит его инструмент: корпус anim VM каждого канонического replay (`V2_ANIM_DUMP`), сделанный игровой сборкой, затем `tools/assets/snes_sfx_map.py --anim-dump … --check`. Нужны ROM SNES DE (`roms/LostVikingsDE.sfc` или `LV_SNES_ROM`) и `assets_raw/` | ~2.5 мин | После изменений инструмента, anim VM или канонических replay |
| `obj_trace_check.sh` | Трасса скрипта по объектам (`V2_TRACE_OBJECT`) печатает то, что хранил VM: цепочка attract в игровой сборке, слот объекта 0 — каждая строка jump с неизменным аккумулятором, каждое поле одно слово | ~5 сек | После изменений макросов исполнителей или трассы |
| `dump_dir_check.sh` | Дампы, которые источники называют сами, идут туда, куда указывает `src/sdl/debug/dumps.h`: кадровый снимок `V2_LADDER_SNAP` в игровой сборке, цепочка attract — в `V2_DUMP_DIR` (с разделителем на конце и без него, и перед `TMPDIR`), в `TMPDIR` без него (`make dump-dir-check`) | ~5 сек | После изменений путей дампов или playtest редактора уровней |
| `cli_check.sh` | Командная строка читается таблицей ключей (`src/sdl/app/cli.h`): `--help`, `--debug-vars` и `--log-channels` печатают и выходят с кодом 0, ничего не отправляя в stderr; неизвестный ключ, голое слово, ключ без нужного значения и ключ со значением, которое он не принимает, завершают запуск с жалобой, usage и кодом выхода 2 до запуска чего-либо — и больше ничего в stderr: запуск, который ничего не выполнил, не пишет отчёты о выходе тестовых сборок. Любая сборка, без игровых данных (`make cli-check`; `BIN=vikings_headless` для headless тестовой сборки) | ~1 сек | После изменений ключей точки входа |
| `log_channels_check.sh` | Каждая строка лога порта находится на канале из `src/sdl/app/log.h`: первые 700 кадров канонического replay в игровой сборке четыре раза — без `V2_LOG` (строки девяти каналов присутствуют), под `V2_LOG=none` (ничего не печатается, кроме вердиктов: строка, напечатанная мимо каналов, здесь падает), `V2_LOG=game` (строки только этого канала, каждая строка первого запуска) и `V2_LOG=-probe,-render` (`make log-channels-check`) | ~10 сек | После добавления строки лога или канала |
| `unit/*.cpp` (`make unit-tests`) | Юнит-тесты чистых частей порта, один бинарный файл (`vikings_unit`: собственные объекты игры с main тестов — ничего из игры не запускается): таблица командной строки (`app/cli.h`), LZSS-декомпрессор частных чтений на специально сделанных потоках (литералы, ссылки в нетронутый ring и через его конец, перекрывающиеся ссылки, размер, обрывающий ссылку в середине, поток, обрывающийся раньше, слишком маленький room, чанк 64K), строки файла опций (числа файла, значения вне диапазона по умолчанию, ключ более старого файла), файл keymap (оба lookup, запись и чтение обратно, файл со своим именем, отсутствие файла), строка batch lockstep (текст, чтение обратно, что не является batch), выбор `V2_LOG` среди каналов лога, хелперы слова из `engine/words.h` (каждое значение на нечётном и чётном адресе, знаковое чтение, два байта store, переполнение offset после FFFF) и инструкции из `engine/x86.h` (каждая против модели, расписанной побитово, для всех 16-битных значений), и typed state carrier из `v2_gamestate.h` на образе собственных тестов (связанный образ заполняет members; store идёт в member и образ, а store только в образ находится; слово по вычисленному адресу достигает members его байтов, на FFFFh без wrap — его high byte уходит за segment, где state хранит шестнадцать байт: связанный образ заполняет их, store только в образ находится там же, загруженное состояние очищает их, копия состояния берёт их с segment; индекс массива за его полем — это слово DS по этому адресу, адрес 16 бит шириной; состояние, которое является своими полями и без образа, читается и записывается теми же именами и по тем же адресам, и состояние копирует другое любого вида). `./vikings_unit <word>` запускает тесты, чьё имя содержит слово. Нужны объекты игровой сборки, без игровых данных | ~1 сек после сборки | Каждый коммит (CI, игровой Linux job) |
| `content_tools_check.sh` | Консольный content pack не зависит от того, где он собирается: `build_content.py` в этом дереве, только из его отслеживаемых файлов (свежий checkout) и в `content-tools/`, как его несут релизные бандлы — один и тот же `.compiled/` и `exe_static.bin` из всех трёх, затем судья бандла для его pack. Нужны `DATA.DAT` и образы консолей (`make content-tools-check`) | ~30 сек | После изменений `tools/assets`, `tools/data` или `content_tools_bundle.sh` |
| `declarations_check.py`, `test_declarations_check.py` | То, что модуль даёт другим, объявлено один раз в его header: ни один файл (порт или сторона оригинала) не объявляет имя, которое header `src/sdl` объявляет, источники порта не объявляют ничего, чего сами не определяют (forward declarations проходят), ни одно имя не лежит в двух headers. Текстовый скан — без компилятора, без игровых данных (`make declarations-check`) | ~5 сек | Каждый коммит (CI) |
| `debug_vars_check.py`, `test_debug_vars_check.py` | Переменные окружения, которые источники читают, и таблица, которую печатает `--debug-vars` (`src/sdl/debug/vars.cpp`), согласованы: ни один источник порта не вызывает `getenv` сам (чтения идут через `debug/vars.h`), каждое чтение называет свою переменную и имеет строку, каждая строка читается, сборки строки — это сборки, которые компилируют чтение — по спискам источников Makefile и условиям `#if` на `V2_ONLY` / `HEADLESS` вокруг него — и его форма согласуется с тем, как берётся значение. Текстовый скан — без компилятора, без игровых данных (`make debug-vars-check`); второй файл — его unit test | ~5 сек | Каждый коммит (CI) |
| `opcode_names_check.py`, `test_opcode_names_check.py` | Обработчики opcode скриптового VM несут слова таблицы декодера: `OP_IDENT` из `tools/data/lvsd.py` имеет слово для каждого opcode 00..D7, таблица движка даёт каждому обработчик с именем `v2_vm_op_<XX>_<word>` (обработчик нескольких opcode по первому из них), каждый обработчик, определённый движком, есть в таблице, и сгенерированные исполнители не вызывают другой. Текстовый скан — без компилятора, без игровых данных (`make opcode-names-check`); второй файл — его unit test | ~5 сек | Каждый коммит (CI) |
| `state_access_check.py`, `test_state_access_check.py` | Функции движка находят состояние игры через `GameState` (`src/sdl/v2_gamestate.h`): ни один файл, перенесённый к нему (файлы движка со скриптовым VM, probes, co-op, сервисы приложения, звуковой мост, render passes и compositor presenter), не берёт DS как указатель, не строит его вид вручную (`v2gs()` игрового DS) и не адресует его образ — word helper, индекс, bulk store, pointer arithmetic или локальный указатель на `g.ds` / `v2_vm_shadow_ds` — и не копирует или не записывает его целиком; места, которые делают это, перечислены в проверке с их причинами — pointer overload перенесённой функции имеет вызывающего, который всё ещё передаёт указатель, и сгенерированные исполнители не называют образ. Текстовый скан — без компилятора, без игровых данных (`make state-access-check`) | ~1 сек | Каждый коммит (CI) |
| `test_fnasm.py` | `tools/dev/fnasm.py` — сравнение вывода компилятора по функциям до и после изменения, которое только перемещает код: что его сравнение извлекает (метки internal-linkage функции, потерявшей `static`, также внутри имён её локальных static и lambdas; числа per-unit initialiser функций; variable, заполненный нулями, как common symbol или как блок нулей), что оно сообщает в своём классе (тот же код с frame slots в другом порядке) и что оно всё ещё должно сообщать (изменённая инструкция, исчезнувшая функция) | ~1 сек | Каждый коммит (CI unit step) |
| `test_content_tools_bundle.py` | `content-tools/` в поставляемом виде достаточно для билдера, на синтетическом архиве и без игровых данных: его модули загружаются, судья pack запускается, судья читает архив судьяемого pack, строки палитры спрайтов сопоставляются с собственными палитра-чанками архива | ~1 сек | Каждый коммит (CI) |
| `test_locale_translation.py` | Собственный русский перевод `locale/ru.json` против его правил: форма файла (code/license/source, `pc` ровно "0".."389"), строки (пустыми только 6 и 257, одна строка, ЗАГЛАВНЫЕ, каждый символ в `tools/assets/ps2p_glyphs.json`) и против английских строк `exe_static.bin` (цитируемые key-токены и цифры совпадают; raw-меню 255..272, кроме 257, — одна строка <= 24 символов) | ~1 сек | Каждый коммит (CI) |
| `test_locale_builtin.py` | Генератор встроенного банка `tools/assets/build_locale_builtin.py`: ru-банк LVLB (header, код, 390 записей, покрытие глифов, детерминизм), закоммиченный `src/sdl/app/locale_builtin.inc` — тот, что рендерит `--check`, его контракт парсится обратно, входы без BAC/ROM/content/Pillow, плохие файлы отклоняются с понятным сообщением, опциональный XTRA-трейлер `extra` | ~2 сек | Каждый коммит (CI) |
| `test_locale_audit.py` | Локальная сверка `tools/assets/locale_audit.py` на синтетических фикстурах: structural-only проход без эталона (exit 0), структурные нарушения — hard errors (exit 1), сравнение с эталоном поднимает review-флаги (не ошибки), `--require-reference` падает без эталона, `--strict` и отчёт | ~2 сек | Каждый коммит (CI) |
| `test_android_sources.py` | Источники Android-сборки (`android/app/jni/src/CMakeLists.txt`) — это игровая сборка Makefile: `CXX_SRCS`/`C_SRCS` читаются самим make (временная печать-цель), группы MT-32 и Nuked-SC55 — ровно исходники их каталогов плюс их мосты, каждый перечисленный файл есть на диске. Нужен make, без игровых данных | ~2 сек | Каждый коммит (CI) |

---

## Формат файла replay

Покадровый журнал событий. Не зависит от SDL (имена действий, не keycodes).

```
# Comments start with #
# Format: <frame> <KD|KU|KR> <ACTION> [seq]
13 KD SPACE      # press SPACE at frame 13 (the engine's game_frame == 13)
15 KU SPACE      # release at frame 15
21 KD LEFT
45 KU LEFT
100 KD F10       # menu trigger
102 KU F10
```

Необязательный 4-й столбец (`seq`) — номер вызова sub_12352 — записи, сделанные
текущим recorder, несут его на каждом событии и воспроизводят на точных
внутрикадровых позициях. Старые 3-столбцовые файлы воспроизводятся по кадровым
часам. `KR` (#86) — typematic repeat удержанной клавиши: записывается только для
клавиш, которые channel букв INT9 [28C] отображает, и воспроизводится ровно как
это — заметка [28C] без side effects edge/latch (зеркалит живые event loops, где
всё, кроме заметки [28C], закрыто `!repeat`).

**Действия** (имена игровых действий; отображаются на SDL keycodes рекордером):
- Movement: `LEFT`, `RIGHT`, `UP`, `DOWN`
- Action: `SPACE`, `RETURN`, `TAB`, `LCTRL`, `RCTRL`, `LALT`, `RALT`
- Letters: `E`, `S`, `D`, `F`, `Q`, `R`, `Y`, `A`, `N`
- Function: `F4`, `F5`, `F6`, `F10`, `ESC`, `M`, `X`, `DEL`
- Numbers: `1`, `2`, `3`
- Debug: `F12` (PGM dump)
- Плюс сырые одиночные буквы/цифры (`a`-`z`, `0`-`9`) для ввода паролей —
  recorder логирует любую такую клавишу даже без keymap entry.

Кадр `0` = до любого вызова input sub_12352.

---

## Запись новых сценариев

Записывайте в **тестовом режиме** (orig + зеркало v2), чтобы replay
воспроизводился бит в бит под headless verify. Нужен `DATA.DAT` в корне
репозитория. См. `replays/SCENARIOS.md` для таблицы сценариев.

```bash
# 1. Build test mode (orig + v2 mirror)
TEST=1 make -j$(nproc)

# 2. Record — play the scenario, then quit (Alt+X or close window)
./tests/record.sh my_scenario
#   → writes replays/my_scenario.inp  + replays/my_scenario.frames

# 3. Verify it replays clean under headless
TEST=1 HEADLESS=1 RELEASE=1 make -j$(nproc)
./tests/scenarios.sh
# Exit 0 = OK, Exit 1 = divergence found (good — bug to investigate!)

# 4. Commit (auto-picked up by scenarios.sh)
git add tests/replays/my_scenario.inp tests/replays/my_scenario.frames
```

`record.sh` запускает тестовый `vikings --record-input=...`. Recorder также
доступен напрямую (`./vikings --record-input=<f>`), плюс с `--debug`, если
сценарию нужны читы F4/F5/F6. Игра (`v2_main.cpp`) тоже записывает, но
запись проверяется против оригинала только в тестовом режиме — записывайте там.

**Рекомендуемая библиотека сценариев** (полный список + что каждый проверяет в
`replays/SCENARIOS.md`):
- `empty.inp` — baseline без ввода ✓ (существует)
- `level0_walk` — ходьба/прокрутка начального уровня
- `viking_switch` — переключение викингов 1/2/3
- `pause` — вход/выход цикла паузы F10
- `inventory` — навигация inventory по Tab + pickup
- `dialog` — открыть + прокрутить + закрыть диалог
- `jump_fall` — гравитация / столкновения
- `item_use` — действие каждого викинга
- `level_transition` — завершение уровня → загрузка следующего уровня

---

## Формат каталога дампов

При расхождении дампы создаются в `--dump-dir=<path>/diverge_f<N>_<source>/`:

```
diverge_f1_A2-render/
├── context.txt           # Human-readable summary (source, frame, level, addr)
├── ds_orig.bin           # 64KB orig DS dump
├── ds_v2.bin             # 64KB v2 shadow DS dump
├── ds_diff.txt           # ASCII: first 100 byte differences (addr, orig, v2)
├── orig_buffer.ppm       # 320×176 PPM of orig drawBuffer (current page)
├── v2_buffer.ppm         # 320×176 PPM of the engine's `frame.render_buf`
└── diff.ppm              # RED pixels where buffers differ, original elsewhere
```

Плюс в родительском каталоге дампов есть `run.log` (полные stderr/stdout).

**Источники** (механизм verify, который сработал):
- `PSNAP` — расхождение состояния DS на фазовой границе
- `A2-render` — разница пикселей в render output
- `gameloop` — полное сравнение DS после игрового цикла
- `audit` — несоответствие последовательности событий SFX
- `audio-sym` — асимметрия таблицы слотов DS
- `trace` — несоответствие трассы по opcode
- `trace-len` — несоответствие числа opcode
- `SEGFAULT` — падение процесса (best-effort dump)

**Просмотр PPM** (любой просмотрщик изображений):
```bash
feh diverge_f1_A2-render/diff.ppm        # RED = diff pixels
xdg-open diverge_f1_A2-render/orig_buffer.ppm
# Compare side by side: orig_buffer.ppm vs v2_buffer.ppm
```

**Просмотр бинарного diff DS**:
```bash
cmp -l diverge_f1_A2-render/ds_orig.bin diverge_f1_A2-render/ds_v2.bin | head -20
# Or use xxd for hex view
xxd diverge_f1_A2-render/ds_orig.bin > /tmp/orig.hex
xxd diverge_f1_A2-render/ds_v2.bin   > /tmp/v2.hex
diff /tmp/orig.hex /tmp/v2.hex | less
```

---

## Коды выхода

| Код | Значение | Действие |
|------|---------|--------|
| **0** | Чисто (replay выполнился, расхождений нет) | Тест прошёл |
| **1** | Обнаружено расхождение | Изучите каталог дампов |
| **2** | Ошибка настройки (нет replay и т. п.) | Исправьте вызов |
| **3** | Достигнут таймаут `--max-frames` | Настройте `--max-frames` или ожидание |
| **4** | Процесс упал (SIGSEGV/SIGBUS/SIGABRT) | Изучите дамп + лог |

Шаблон CI:
```bash
./tests/smoke.sh
case $? in
    0) echo "PASS";;
    1) echo "FAIL: divergence"; exit 1;;
    2|3|4) echo "ERROR: setup/timeout/crash"; exit 2;;
esac
```

---

## Справочник CLI

```
./vikings_headless --replay-input=<file> [options]

Required:
  --replay-input=<file>       Recorded input file (frame-based events)

Options:
  --dump-dir=<path>           Output dir for divergence dumps
                              (default: /tmp/headless_<pid>/)
  --max-frames=<N>            Exit cleanly after N frames (default: from env)
  --seed=<N>                  PRNG seed for determinism (default: 0)
  --debug                     Enable F4/F5/F6 debug cheats
```

---

## Подробный разбор fuzz с управлением покрытием (`fuzz_coverage.py`)

**Идея**: использовать отчёт покрытия opcode B5, чтобы направлять fuzz к редким
участкам кода.

**Алгоритм**:
1. Bootstrap: запустить существующие corpus inputs (`tests/replays/*.inp` +
   `/tmp/headless_corpus/*.inp`), чтобы установить базовое покрытие (какие
   opcode выполняются).
2. Каждая итерация:
   - выбрать случайный corpus input, мутировать (insert/delete/swap/duplicate
     событий)
   - запустить через headless, разобрать B5 coverage report из `run.log`
   - если мутированный input выполняет новые opcodes → сохранить в corpus
   - если расхождение/краш → сохранить в `/tmp/headless_bugs/`
3. Периодически печатать статистику: рост покрытия, размер corpus, найденные
   баги

**Цель**: 209/216 основных opcode VM никогда не выполняются в типичной игре →
огромная непроверенная поверхность. Fuzz с управлением покрытием постепенно
добирается до этих веток.

**Вывод**:
- `/tmp/headless_corpus/cov_<timestamp>_<seed>.inp` — inputs, которые нашли
  новое покрытие
- `/tmp/headless_bugs/cov_bug_<timestamp>_<seed>/` — падающие inputs + дамп

**Операторы мутации**:
- `insert` — добавить случайное событие на случайный кадр
- `delete` — удалить случайное событие
- `swap_frame` — сдвинуть время события на ±50 кадров
- `change_action` — поменять действие (LEFT → RIGHT и т. п.)
- `duplicate` — клонировать событие рядом

**Условия остановки**:
- выполнено N итераций
- Ctrl-C (corpus + баги сохранены)

---

## Рабочий процесс разбора ошибок

Когда fuzz находит расхождение:

```bash
# 1. Reproduce locally with exact seed + input
./vikings_headless \
    --replay-input=/tmp/headless_bugs/cov_bug_*/replay.inp \
    --seed=<same-seed-from-dir-name> \
    --dump-dir=/tmp/triage
# Same divergence at same frame → 100% reproducible

# 2. Examine dump
cat /tmp/triage/diverge_*/context.txt
# source: ... frame: ... detail: ...

# 3. Visual diff
feh /tmp/triage/diverge_*/diff.ppm

# 4. DS state diff
head -20 /tmp/triage/diverge_*/ds_diff.txt

# 5. Minimize input (binary search):
# Copy replay, delete second half → re-run, if still fails → smaller
# Iterate until minimal reproducer

# 6. Classify:
#   - PSNAP divergence → look at addr → known bug class? (#114 page-flip, #156 selector, etc.)
#   - A2-render → render bug → check ladder/dialog/HUD area
#   - audit → SFX timing
#   - trace → per-opcode → exact opcode at index N

# 7. Fix root cause OR document expected divergence with --skip pattern
```

---

## Заметки о производительности

**Скорость headless** (без SDL_Delay, без display sync):
- Один пустой replay run: ~0.5 сек на 200 кадров
- Полный walkthrough уровня (~5000 кадров): ~10 сек
- Fuzz harness 100 seeds: ~5-10 мин
- Coverage fuzz 10000 iter: ~2-3 часа

**Детерминизм**:
- Те же `--seed` + тот же input → ИДЕНТИЧНЫЙ вывод при каждом запуске
- Проверено: повторный запуск seed=42 даёт бит-точно то же расхождение на том же
  кадре
- Требуется для CI: упавший тест должен воспроизводиться на машине разработчика

---

## Структура файлов

```
tests/
├── README.md              # This file
├── smoke.sh               # Tier 0
├── scenarios.sh           # Tier 1
├── fuzz_harness.sh        # Tier 2 (random)
├── fuzz_gen.py            # Random input generator (used by fuzz_harness)
├── fuzz_coverage.py       # Tier 3 (coverage-guided)
└── replays/
    ├── empty.inp          # baseline: no input
    └── <your_scenarios>.inp
```

Файлы реализации:
```
src/sdl/headless/
├── headless_main.cpp      # CLI parse + init
├── headless_dump.h        # PPM writer + divergence hook API
├── headless_dump.cpp      # Implementation
└── headless_audio_stub.cpp # AudioPool stubs (no adlmidi)
```

---

## Интеграция с CI

### Пример GitHub Actions

```yaml
# .github/workflows/headless-tests.yml
name: HEADLESS tests
on: [push, pull_request]
jobs:
  smoke:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - run: sudo apt-get install -y libsdl2-dev
      - run: TEST=1 HEADLESS=1 RELEASE=1 make -j$(nproc)
      - run: ./tests/smoke.sh

  scenarios:
    if: github.event_name == 'pull_request'
    runs-on: ubuntu-latest
    needs: smoke
    steps:
      - uses: actions/checkout@v4
      - run: sudo apt-get install -y libsdl2-dev
      - run: TEST=1 HEADLESS=1 RELEASE=1 make -j$(nproc)
      - run: ./tests/scenarios.sh
      - uses: actions/upload-artifact@v4
        if: failure()
        with:
          name: divergence-dumps
          path: /tmp/headless_scenario_*/
```

### Pre-commit hook

```bash
# .git/hooks/pre-commit
#!/bin/bash
TEST=1 HEADLESS=1 RELEASE=1 make -j$(nproc) > /dev/null 2>&1 || { echo "Build broken"; exit 1; }
./tests/smoke.sh || { echo "Smoke test failed — see /tmp/headless_smoke_*/run.log"; exit 1; }
```

### Интеграция с `git bisect`

```bash
# Find which commit broke smoke test
git bisect start
git bisect bad HEAD
git bisect good <known-good-sha>
git bisect run ./tests/smoke.sh
# → identifies regressing commit automatically
```

---

## Математический контракт

```
HEADLESS_PASS(input, seed) ⟺ ∀ frame f ∈ [0, max_frames]:
    π_DS(T_orig^f(S₀(seed), input))    ≡ π_DS(T_v2^f(S₀(seed), input))
  ∧ π_render(T_orig^f(S₀(seed), input)) ≡ π_render(T_v2^f(S₀(seed), input))
  ∧ π_audio(T_orig^f(S₀(seed), input))  ≡ π_audio(T_v2^f(S₀(seed), input))

Exit code 0 ⟺ HEADLESS_PASS
```

То есть headless сводит "корректен ли v2 для input I" к решаемому свойству с
кодом выхода shell. См. `HEADLESS_MODE_ANALYSIS.md` §3.2 для полной формализации.

---

## Устранение неисправностей

**`vikings_headless: command not found`** → не собран. `TEST=1 HEADLESS=1 RELEASE=1 make -j$(nproc)`.

**`--replay-input is REQUIRED`** → headless всегда нужен файл replay. Используйте `empty.inp` для smoke.

**Smoke test всегда падает на f=1** → базовое расхождение render (известная
проблема, orig/v2 first-frame mismatch). Нужно исследование, пока fuzz не
нашёл новые баги.

**Нет отчёта B5 в run.log** → расхождение сработало до выполнения opcode.
Обычно при render-расхождении на f=1. Запускайте меньшие тестовые сценарии,
чтобы собрать покрытие.

**Fuzz repeatedly находит только тот же баг** → все мутации попадают в ту же
базовую проблему. Сначала исправьте базу, тогда fuzz найдёт новые уникальные
баги.

**Каталог дампов пуст после FAIL** → headless упал до достижения hook
расхождения (SIGSEGV при init). Проверьте `run.log` на backtrace.

---

## Связанные документы

- **`../HEADLESS_MODE_ANALYSIS.md`** — полный архитектурный анализ + математика
- **`../V2_ONLY_REIMPLEMENTATION_AUDIT.md`** — источники расхождений V2_ONLY
- **`../CLAUDE.md`** — правила проекта (100% bit-exact orig)