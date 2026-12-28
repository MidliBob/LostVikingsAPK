[English](LVD_LANGUAGE.md) | **Русский**

# .lvd — логический язык скриптов мира (уровень C, минимум)

`.lvd` — это то, что логический редактор показывает для скрипта мира
(`/logic/<cid>?lang=lvd` в `tools/assets/edit_server.py`) и то, что
читает/пишет `tools/data/lvsd.py`. Это читаемый слой поверх free-form
`.lvsf` (docs2/DSL_SPEC.ru.md, v1.5):

* одно высказывание = одна инструкция object-кода (строка `o XX …` в .lvsf)
  или одна команда anim-кода (строка `a XX …`);
* компилятор понижает каждое высказывание обратно в ровно эту инструкцию и
  передаёт текст в `lvs_full.compile_free` — единственное место, которое
  раскладывает байты;
* data-блобы, алиасы и якоря палитр проходят дословно.

Поэтому логика опкодов — проверенная логика движка
(`src/sdl/engine/vm_ops*.cpp`, `vm_collision.cpp`), а язык только называет
вещи. `python3 tools/data/lvsd.py check` декомпилирует шесть скриптов и
компилирует их обратно: каждый чанк должен быть байт-идентичным.

## Форма файла

```
chunk 01C1 size 48972              ; a lower bound: the size follows the content
alias S_1500 = S_14FF+1            ; two decode frames sharing bytes (rare)
palette P_3BF6:                    ; @3BF6 — a palette block (see Palettes)
    rgb 0, 0, 0   ; 0
    rgb 62, 62, 62   ; 1
    ...
class baleog record=00 sprite=FFFE flags=01 entry=baleog_anim rest=0300…
state baleog_anim:                 ; @3850
    goto S_5C87
state baleog_spawn:
    self.state_187d = 0x63
    self.type_id = 0x2F
    anim baleog_a7
    self.flags |= 0x2000
    anim_step
    if 0x2F == [level] goto S_13DB
    yield
anim baleog_a7:                    ; @403A — an anim stream (see Animations)
    sprite 0
    wait 4
    goto baleog_a7
blob <hex>                         ; data with no reference from the code (dead)
```

* `;` начинает комментарий. Высказывания имеют отступ в четыре пробела (кейсы
  switch — в восемь), внутренние метки func — в два; всё остальное начинается
  с колонки 0.
* `state NAME:` задаёт имя кодовой метки. NAME — словариное имя, автоматическое
  имя-владелец или имя, написанное вручную (буквы, цифры, `_`; не четыре hex-
  цифры). Цели `goto` / `call` / `entry=` используют те же имена.
  Автоматические имена берутся из класса, который владеет кодом: `erik_12` —
  12-е состояние (по адресу) класса с именем `erik`, `t84_3` — 3-е безымянной
  записи 0x84, `shared_67_79_84_1` — код, достижимый из трёх классов.
  Переименуйте класс в `lvs_names.json` и все его автоматические имена
  последуют за ним; рукописное имя в словаре или в тексте всегда побеждает.
* `class NAME record=T sprite=W flags=B entry=STATE rest=<hex>` — одна запись
  таблицы класса (template-запись 0x15 байт). Имя берётся из `lvs_names.json`
  (`t10`, когда имя отсутствует).
* Раскладка: записи класса стоят на своих табличных слотах; всё остальное —
  код, anim-код, data-блобы `blob <hex>` — раскладывается в порядке файла, и
  каждая ссылка является меткой, поэтому вставка или удаление высказывания
  где угодно просто сдвигает всё последующее. Мёртвую строку `blob` можно
  просто удалить. Единственное ограничение — template-буфер: скрипт крупнее
  49152 байт — ошибка компиляции, говорящая, на сколько.

## Высказывания

Управление: `yield` `nop` `return` `exit` `despawn` `goto L` `call L`
`anim NAME` (или `anim =HHHH` для сырого указателя) `palette NAME` (op 13 d9:
палитра диалога финала), `quit_to_dos pad a,b`, `hud_to_viewport pad a,b`
(остальные суб-команды op 13; два байта pad никогда не читаются).

Ветвления: `if <cond> goto L` и `if <cond> call L` (семейства call пушат
адрес возврата). `search_*(f=N) goto L` — поиски по объектам. Формы условия —
это опкоды compare, bit-test, probe, collision и scan движка — смотрите таблицу
`OPS` в `lvsd.py`, например `if acc == 0x2F`, `if acc >=s self.timer`,
`if acc != bit(self.flags & 0x40)`, `if probe_down(5)`, `if coll_155d6(f=2)`,
`if !in_viewport(self)`.

Аккумулятор: у VM один аккумулятор, `acc`. Загрузки: `acc = 5`, `acc = self.f`,
`acc = [global]`, `acc = partner.f`, `acc = random()`, `acc = bit(self.f & MASK)`.
Записи / read-modify-write: `self.f = acc`, `[g] += acc`, `partner.f &= acc`,
`self.f +=hflip acc` (сложение или вычитание по биту flip), `self.f = (acc <<= 8)`,
`set_partner acc`, `spawn_rec[+0] = acc`, `self.f = setbit(self.f, MASK, acc)`,
`[g] |= (acc ? MASK : 0)`.

Свёрнутая форма: когда сразу после загрузки идёт высказывание, использующее
`acc` один раз, и это высказывание не является целью прыжка, два пишутся как
одно:

```
self.timer = 0x40            ;  acc = 0x40  +  self.timer = acc
if 0 != self.state_18a5 call S_197F   ;  acc = 0  +  if acc != self.state_18a5 call …
[0208] += partner.world_x    ;  acc = partner.world_x  +  [0208] += acc
```

Левый операнд — всегда загрузка аккумулятора; компилятор разворачивает свёрнутую
форму обратно в две инструкции (какая именно загрузка — видно из формы значения).
Пишите `acc = X` отдельной строкой, когда следующее высказывание должно остаться
целью прыжка или использует `acc` дважды. Битовые записи тоже сворачиваются:
`self.f = setbit(self.f, 0x40, bit(0x40 & 0x40))`, `[g] |= (bit(...) ? M : 0)`.

Блоки switch: два и более подряд идущих compare-and-branch над одним значением
сворачиваются в блок, один кейс на строку, отступ восемь пробелов:

```
    switch self.state_18f5:        ;  acc = self.state_18f5; if acc == 1 goto …  (per case)
        1 -> t67_23
        2 -> t67_24
    select self.state_18f5:        ;  acc = 1; if acc == self.state_18f5 goto …  (per case)
        1 -> t67_23
```

`switch` загружает значение и сравнивает его с каждым литералом (опкоды с
загрузкой из поля), `select` загружает каждый литерал и сравнивает его со
значением (опкоды с загрузкой литерала). Оба проверяют одно и то же; два
ключевых слова разделяют две последовательности опкодов, поэтому свёртка точна.
Строка кейса — `N -> label`.

Речь: семи-высказывательная идиома bubble сворачивается в одну строку —

```
    say partner=4 dy=-0x1C cmd=0x110D id=0x5D edge=2
```

она заменяет `set_partner 4` (говорящий викинг: слот объекта 0/2/4),
`[0206], [0208] = delta(partner)` (колонка/строка bubble из позиции партнёра),
`[0208] -= 0x1C` (`dy=+N` для `+=`), `cmdq_push(6, 0x110D)`,
`text(id=0x5D, edge=2, x=[0206], y=[0208])` (`edge` — литерал или `self.f`),
`cmdq_push(4)`, `cmdq_push(2)` — в этом порядке, без ничего между ними. Любое
отклонение остаётся записанным явно.

Идиома (уровень C): фиксированные прогоны высказываний, которые декомпилятор
сворачивает в одну строку, а компилятор пишет обратно байт за байтом — низкая
форма тоже всегда принимается.

```
    if self.flags#08 & 0x40#0C goto L        ;  acc = bit(1 & 0x1#00); if acc == bit(self.flags#08 & 0x40#0C) goto L
    if !(self.flags#08 & 0x40#0C) goto L     ;  acc = bit(1 & 0x1#00); if acc != bit(...) goto L
    if bit(self.flags#08 & 0x40#0C) == 0 goto L   ;  acc = bit(0 & 0x1#00); if acc == bit(...) goto L   (!= 0: the != branch)
    if same_facing(partner) goto L           ;  acc = bit(self.flags#08 & 0x40#0C); if acc == bit(partner.flags#08 & 0x40#0C) goto L
    if self.spawn_pool & [switches] == self.spawn_pool goto L   ;  [tmp_a] = self.spawn_pool; [tmp_a] &= [switches]; if self.spawn_pool == [tmp_a] goto L
    hurt partner event=7 amount=2 facing     ;  partner.event = 7; partner.event_arg = 2; partner.event_arg = setbit(partner.event_arg, 0x8000#1E, bit(self.flags#08 & 0x40#0C))
    anim_by_viking erik=A, baleog=B, olaf=C goto L   ;  select self.anim_idx: 0 -> b, 2 -> c; anim A; goto L;  b: anim B; goto L;  c: anim C; goto L
```

Четыре написания bit-test разделяют четыре пары опкодов (константный бит 0 или
1, `==` или `!=`); `call` заменяет `goto` для семейств call. гейт по маске
читается как «каждый бит A выставлен в B» (`!=`: не каждый бит) — слова
переключателей `[switches]` / `[switches_b]` / `[hints_done]` против пула
объекта. `hurt`: тип события, количество и бит направления количества, берётся
из facing наносящего. `anim_by_viking` также заменяет два боковых состояния
(`b`, `c`), которые компилятор пишет сразу после блока; `fallthrough` в конце
значит, что состояние olaf не имеет `goto` и проваливается в следующий блок.
Состояние, у которого последнее высказывание — прыжок на себя, пишется как
`loop NAME:` с неявным прыжком. Имена полей тоже берутся из словаря
(`fields`: `event` / `event_arg` для `state_18a5` / `state_18cd` движка).

Ярус 2 (идиома уровня состояний, точные и двусторонние, как строки выше; найдены
пересчётом форм высказываний шести скриптов):

```
    if bit(self.flags#08 & 0x40#0C) == bit(1) goto L   ;  acc = bit(self.flags#08 & 0x40#0C); if acc == bit(1 & 0x1#00) goto L
    if bit([input_edges] & 0x80#0E) != bit(1) goto L   ;  the value loaded FIRST (`!= bit(1)`, `== bit(0)`, `!= bit(0)` likewise)
    bits [input_edges]:                                ;  two or more `== / != bit(1)` tests of one word in a row, goto only
        0x8000#1E -> gameover_ctl_yes                  ;  == bit(1)
        !0x40#0C -> gameover_ctl_statues_password      ;  != bit(1)
    anim erik_a_walk goto erik_walk                    ;  anim A  +  goto B  (a jump back to the state itself stays `loop X: anim A`)
wait_anim statue_hide_wait goto statue_done            ;  loop X: anim_step / yield / nop / if anim_timer_zero goto L
wait_anim bird_windup flags_set goto bird_fly          ;  the same behind `flags_set 0x2000`
watch trex_idle: if 0 != self.event call trex_on_hurt  ;  loop X: yield / nop / if C call L  (any if…call)
```

Зеркальный bit-test — тот же тест, что `if X & M goto L`, с двумя загрузками в
другом порядке (сначала бит значения, потом константа): два написания разделяют
два порядка опкодов, точно как `switch` / `select`. `wait_anim` и `watch` —
целые состояния в одну строку (колонка 0): состояние исполняет свою анимацию
(или делает yield) каждый кадр, пока ветка не сработает; неявный `goto X` в
конце — собственный цикл.

Формы каналов (опкоды, чьи операнды — типизированные каналы): `spawn(t=10, x=…,
y=…, pool=…, fl=…)`, `tile[x,y] = v`, `a, b = delta(nearest_vik)`,
`a, b = quad(x, y)`, `l = tile_type(x, y)`, `text(id=…, edge=…, x=…, y=…)`,
`vel_to(x=…, y=…)`, `aim(x=…, y=…, thr=N)`, `if probe_at(NN, x=…, y=…) goto L`.
Значение канала — литерал, `self.f`, `[g]`, `partner.f`, `random()` или низкий
`ch5` / `ub6(XX)` / `ub7(XXXX)`; целью канала может быть `self.f`, `[g]`,
`partner.f` или `drop`.

Звуки: `sfx NAME vol V` играет последовательность NAME (op 02; слово — V<<8 |
последовательность — PC-драйвер читает байт последовательности, V — байт громкости
консоли, сохранённый для SNES-сборки), `sfx_stop NAME` останавливает её (op 04).
NAME берётся из словаря `sfx` (`speech_blip`, `arrow_break`, `slide_loop`, …) или
является номером последовательности.

Всё, чего нет в более красивой форме, сохраняет имя движка (`res_deduct(partner)`,
`cmdq_push(6, N)`, `pal_shade(r,g,b)`, `mark_anim_sub`, …) или сырой
`opXX <hex>`.

## Функции

У VM есть `call` (op 05: адрес возврата идёт в единственное поле OBJ_ALT_PC
объекта) и `return` (op 06). Стека нет: второй call — или любой call-branch,
такой как семейства collision — до возврата перезаписывает адрес. `func` — это
подпрограмма, которая уважает это:

```
func t60_5:                     ; @5C1E
    if self.timer == 0 goto t60_6
    self.timer -= 1
    return
  t60_6:                        ; an inner label: a block of the same func
    anim A_5F10
    return
    ...
    call t60_5(self.state_187d = 3, acc = 1)
```

* `func NAME:` объявляет её; идущие после блоки под внутренними метками
  `  NAME:` (два пробела, затем имя) принадлежат ей — вплоть до следующей
  строки `state` / `func` / класса / данных. Декомпилятор пишет `func` для
  каждой цели call, чей прогон блоков квалифицируется (самый длинный такой
  прогон), всё остальное остаётся `state` (её всё ещё можно вызвать — это
  просто не проверяется).
* Правила, проверяемые компилятором на каждом `func` (какое нарушение —
  называет свою строку): заголовок входит только через `call` (без goto, без
  кейса, без class entry, и код перед ним не проваливается в него — `yield`
  проваливается по времени); внутренняя метка входит только изнутри func, её
  никогда не вызывают и она не class entry; нигде внутри нет `call` /
  `if … call`; последний блок заканчивается `return`, `goto`, `exit` или
  `despawn` (ничего не выпадает из func). Ветвления ИЗ func в состояние
  разрешены: поток уходит без возврата, и VM это не смущает. Циклы внутри
  (`goto` назад на заголовок или внутреннюю метку) разрешены.
* Аргументы: `call F(self.f = N, [g] = N, partner.f = N, acc = X)` — это ровно
  literal-записи, затем опциональный `acc = X`, затем `call F` — в этом
  порядке, потому что запись использует аккумулятор. Значение, которое функция
  оставляет в `acc`, — её результат по соглашению; ничего этого не форсирует.

## Templates

Author-шаблоны — односторонняя часть языка: компилятор раскрывает их, прежде
чем читает что-либо ещё, декомпилятор их никогда не пишет (скрипты игры
остаются в точных формах выше, `lvsd.py check` не затронут). Шаблон — именованный
фрагмент текста с параметрами:

```
template blink(anim, next):          ; the header, at column 0
state @wait:                         ; @name: a label local to the template —
    anim $anim goto $next            ;   unique per instantiation (u3_wait)
loop @spin:
    yield
    nop
    if anim_timer_zero goto @wait
end                                  ; the terminator, at column 0
use blink(anim=erik_a_walk, next=erik_walk)      ; column 0: the body as written
state erik_walk:
    use step(where=erik_walk)        ; indented: a body of statements only
```

* `$name` (или `${name}`) заменяется текстом аргумента; каждый параметр должен
  быть задан (`use NAME(a=X, b=Y)`), неизвестные имена — ошибки, неразрешённый
  `$` в теле — ошибка.
* `@label` становится `u<N>_label` для N-го `use` файла, в строке заголовка и
  в каждой ссылке, так что шаблон можно использовать дважды.
* `use` в колонке 0 может порождать целые состояния (в его теле есть
  заголовки); отступной `use` можно порождать только высказывания. Шаблоны могут
  использовать шаблоны (не глубже восьми уровней).
* `lvsd.py selftest` (он же часть `check`) компилирует текст шаблона и тот же
  текст, написанный вручную, и сравнивает байты.

## Анимации

Anim-поток — программа anim-VM (v2_vm_exec_anim_cmd): object-код запускает его
через `anim NAME`, движок исполняет по одному каду за тик вплоть до конца
кадра, а sub-sprite-ы объекта — то, что он двигает. Каждая метка `A_xxxx:` в
.lvsf — это заголовок `anim NAME:` (словарное имя из `anims` в lvs_names.json,
иначе автоматическое имя-владелец `<class>_a<k>` — k-я anim-метка по адресу,
достижимая из кода этого класса — иначе `A_xxxx`); её команды — отступные
высказывания:

```
anim erik_a3:                   ; @2618
    bank 0xE3                   ; 17: sprite bank = chunk id
    type 2                      ; 15: sprite type (renderer) + strip count
    sprite 5                    ; 14: decompress image 5 into the sub-sprite buffer
    frame 0                     ; 01: sub-sprite frame(s), one per sub-sprite
    x -16, 0                    ; 08: sub-sprite x = object x + N, one per sub-sprite
    y 0, 0                      ; 0A
    pal 6                       ; 0C: colour bank bits of the sprite flags ((N << 3) & 0x70)
    sfx 0x50 vol 0x7F           ; 02: play sequence 0x50 (the vol byte is the console's; the PC ignores it)
    wait 4                      ; 0F: end of frame, 4 ticks
    yield                       ; 0E: end of frame, the next tick continues here
    dx -4                       ; 07: masked: sub-sprite x += N; unmasked: object velocity x += N
    dy 2                        ; 09
    frame += 1                  ; 00: advance every (masked: matching) sub-sprite by N frames
    mask 2                      ; 0D: sub-sprite class mask for the rest of this frame
    class 1, 2                  ; 13: the sub-sprite classes that `mask` selects
    flip_x                      ; 10 (flip_y = 11, flip_xy = 12): XOR the flip bits
    hide                        ; 18 (show = 19): OR 0x4000 / AND 0x9FFF — a hidden sprite is skipped by every draw pass
    call erik_a9                ; 05: run another stream, `return` (06) comes back here
    goto erik_a3                ; 03
    stop                        ; 1A: the anim ends (pc = FFFF)
    skip 0x58                   ; 04: one dead byte (`skip N #16` = command 16, the same effect)
    int3                        ; 0B
```

Списки по sub-sprite (`frame`, `x`, `y`, `pal`, `class`) несут столько
значений, сколько команда потребляет для этого объекта — статический прогон
декодера потока (tools/data/anim_static.py) — так что список копируется как
есть, а новый получает одно значение на sub-sprite, который есть у класса (одно
на каждый совпадающий sub-sprite под `mask`). `goto`, `call` и `return` внутри
потока — это anim-VM, а не object-кода: строка стоит под заголовком `anim`.

## Палитры

`palette NAME:` — заголовок блока палитры: те 48 байт, которые высказывание
op 13 d9 (`palette NAME`) копирует в строки диалога DAC
(v2_vm_op_13_palette_hud_quit): шестнадцать строк `rgb r, g, b`, 6-битные значения
VGA (0..63), индекс цвета в комментарии. Имя — машинное `P_xxxx`, если автор не
назвал его (`palette gold_text:`). Блок другой длины пишется так же: три байта
на строку, остаток как `blob`.

## Токены операндов

* Поля: имена `OBJ_*` из `src/sdl/v2_ds_layout.h`, в нижнем регистре
  (`world_x`, `timer`, `state_187d`). Байт в инструкции — это INDEX поля; когда
  имя достигается несколькими индексами, токен несёт его: `flags#08`.
* Глобалы: `[name]` с layout-именами (`[level]`), словариными именами `mem` из
  lvs_names.json (`[switches]`, `[tmp_a]`, `[crane_ctl_0]` — они перекрывают
  layout-имя этого слова) или `[HHHH]`. Имя должно отображаться в один адрес;
  неоднозначное откатывается к `[HHHH]`.
* Битовые маски: `0xMASK`, с `#idx`, когда несколько mask-индексов делят значение
  (`0x8000#1E`).
* Литералы: десятичные или `0x…`; знаковые сравнения берут отрицательные литералы.
* Указатели anim: `A_xxxx` (метки anim-кода), звуки: `sfx N`.

## Имена

`tools/data/lvs_names.json` — `states` (`"1C1:3853": "baleog_spawn"`),
`classes` (`"*:01": "erik"`, или по скрипту `"1C1:10"`), `anims`
(`"1C1:2618": "erik_a_walk"`), `pals` (`"1C6:3BF6": "pal_trex_blue"`),
`mem` (`"023C": "crane_ctl_0"` — слова DS, глобальные для шести скриптов), `sfx`
(`"1C": "arrow_break"` — звуковые последовательности: `sfx arrow_break vol 0x7F` /
`sfx_stop slide_loop` в object-коде и `sfx zap vol 0x7F` в anim-потоках;
число всегда принимается вместо имени), `fields` (`"state_18a5": "event"` —
поля объекта поверх имён OBJ_*). Имена anim берутся из состояний, которые
задают поток (`scorpion_a_attack` из `scorpion_attack`), `_cont` для continuations,
достижимых только из другого потока, `_sub` для вызываемого sub-потока,
`<class>_a_default` для потока, который не задаёт код (собственный запись).
`lvsd.py seed` заполняет записи-входы (`<class>_anim` / `<class>_spawn`);
всё остальное называет рука по мере понимания скриптов. Имя — это view:
переименование состояния не меняет ни одного байта. Имена классов глобальны
(`*:XX`) — таблица класса одинакова в шести скриптах — если только тип не является
другим объектом в одном скрипте (`1C2:4A`); они следуют руководству (manual) и
walkthrough-ам (клавиши, бомбы, силовые поля, телепорты, полосатые двери;
зелёные/красные пришельцы, T-rex, пещерный человек, улитка, скорпион, мумия,
страж с копьём, pounders, робот-пушка). Рукописные имена anim берут форму
`<class>_a_<what>`, чтобы они никогда не сталкивались с именем состояния
(`lvsd check` отклоняет имя, общее для состояния и anim, и помечает хвост `_w`
или двойное подчёркивание, оставшееся от пакетного переименования). Меняйте
имена инструментом, а не правкой автоматических номеров: нумерация
`shared_XX_N` / `<class>_N` сдвигается, как только добавляется словарное имя,
поэтому пакетная правка по этим номерам посадит вас не на те состояния.
`lvsd.py rename CID NAME NEW` (или `@ADDR NEW`, `--all` для каждого скрипта,
который показывает NAME) пишет запись по адресу; `lvsd.py rename-class XX NEW [CID]`
переименовывает класс; `lvsd.py propagate SRC [DST ...]` копирует имена
состояний одного скрипта на остальные там, где тот же код (набор владельцев +
нормализованные высказывания) ещё не имеет имени.

## Редактор

`/logic/<cid>?lang=lvd`: левая панель — листинг .lvd со ссылками на цели
`goto`/`call`/`entry`, правая панель редактирует текст; check / compile →
scratch / pack / play / revert — это цикл уровня B. Compile сохраняет понижанный
`.lvsf` (то, что потребляют пакер и сценные шаблоны) и исходный `.lvd` рядом с
ним; более поздняя прямая правка `.lvsf` превосходит копию `.lvd`.