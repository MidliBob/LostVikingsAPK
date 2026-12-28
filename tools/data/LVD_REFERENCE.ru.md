[English](LVD_REFERENCE.md) | **Русский**

# Справка по высказываниям .lvd

Сгенерировано `python3 tools/data/lvsd.py ref` из таблиц в lvsd.py — не редактировать; язык
сам описан в LVD_LANGUAGE.ru.md. Каждое высказывание понижается ровно в один опкод с
показанными байтами операнда; семантика опкодов — движковая (src/sdl/engine/vm_ops*.cpp, vm_collision.cpp).

## Object-код

### Управление

| op | высказывание | примечания |
|---|---|---|
| 00 | `yield` | |
| 01 | `nop` | |
| 06 | `return` | |
| 0F | `exit` | |
| 10 | `despawn` | |
| 03 | `goto L` | L — имя состояния (или `=HHHH`) |
| 05 | `call L` | адрес возврата идёт в OBJ_ALT_PC (одно на объект) |
| 19 | `anim L` | запуск anim-потока L |
| 13 d9 | `palette L` | копирует 48-байтовый блок палитры L в строки диалога DAC |
| 13 01 | `quit_to_dos pad a,b` | два байта за суб-командой никогда не читаются |
| 13 11 | `hud_to_viewport pad a,b` | два байта за суб-командой никогда не читаются |

### Высказывания с фиксированными операндами

Виды операндов: `w` = N (16-битный литерал); `ws` = N (знаковый 16-битный литерал); `b` = N (байт); `r` = N (сырой байт); `v` = N (знаковый байт); `f` = self.field (имя OBJ_*, `#idx` при неоднозначности); `p` = partner.field; `g` = [global] (layout-имя или 4 hex-цифры адреса); `m` = 0xMASK (`#idx` при неоднозначности).
Высказывание-ветка (`if …`, `search_*`) заканчивается `goto L`; ветка-вызов — `call L`. `acc` — аккумулятор.

| op | высказывание | байты операнда | вид |
|---|---|---|---|
| 02 | `sfx {0}` | w |  |
| 04 | `sfx_stop {0}` | b |  |
| 07 | `hflip if !(self.flags&0x40)` | — |  |
| 08 | `hflip if self.flags&0x40` | — |  |
| 09 | `vflip if !(self.flags&0x80)` | — |  |
| 0A | `vflip if self.flags&0x80` | — |  |
| 0B | `hflip` | — |  |
| 0C | `vflip` | — |  |
| 0E | `mark_anim_sub` | — |  |
| 11 | `res_deduct(partner)` | — |  |
| 12 | `res_deduct(partner) #12` | — |  |
| 17 | `vel {0},{1} anim_tbl=0` | v v |  |
| 18 | `vel {0},{1} anim_tbl=partner` | v v |  |
| 1A | `if coll_155d6_vik(f={0}) call L` | b | ветка-вызов |
| 1B | `obj0.vel {0},{1} obj0.anim_tbl=self` | v v |  |
| 1C | `if anim_timer_zero goto L` | — | ветка |
| 1D | `if coll_156c0_vik(class={0}) call L` | w | ветка-вызов |
| 1E | `if probe_up0({0}) goto L` | b | ветка |
| 1F | `if probe_down({0}) goto L` | b | ветка |
| 20 | `if probe_lr({0}) goto L` | b | ветка |
| 21 | `if probe_rl({0}) goto L` | b | ветка |
| 22 | `if probe_up({0}) goto L` | b | ветка |
| 23 | `if probe_down2({0}) goto L` | b | ветка |
| 24 | `if probe_lr_fix({0}) goto L` | b | ветка |
| 25 | `if probe_rl2({0}) goto L` | b | ветка |
| 2C | `search_vik_up(f={0}) goto L` | b | ветка |
| 2D | `search_next_vik` | — |  |
| 2E | `shake_x({0})` | w |  |
| 2F | `anim_step` | — |  |
| 30 | `if probe_front(f={0}) goto L` | b | ветка |
| 31 | `if probe_front2({0}) goto L` | b | ветка |
| 32 | `if coll_15788(f={0}) call L` | b | ветка-вызов |
| 33 | `if coll_up_157eb(f={0}) call L` | b | ветка-вызов |
| 35 | `search_all_up(f={0}) goto L` | b | ветка |
| 36 | `search_next_all` | — |  |
| 37 | `if coll_155d6(f={0}) call L` | b | ветка-вызов |
| 38 | `if coll_156c0(class={0}) call L` | w | ветка-вызов |
| 39 | `discard3 {0},{1},{2}` | r r r |  |
| 3A | `res_deduct(partner) #3A` | — |  |
| 3B | `shake_y({0})` | w |  |
| 3C | `if coll_down_1584e(f={0}) call L` | b | ветка-вызов |
| 3D | `pal_shade({0},{1},{2})` | r r r |  |
| 3E | `pal_shade_off` | — |  |
| 3F | `sprites_hide` | — |  |
| 40 | `sprites_show` | — |  |
| 42 | `cmdq_push(2)` | — |  |
| 43 | `cmdq_push(4)` | — |  |
| 46 | `cmdq_push(6, {0})` | w |  |
| 47 | `nop47` | — |  |
| 4B | `flags_set 0x2000` | — |  |
| 4C | `pal_shade2({0},{1},{2})` | r r r |  |
| 4D | `pal_shade2_off` | — |  |
| 4E | `if !platform0 goto L` | — | ветка |
| 4F | `if !platform goto L` | — | ветка |
| 51 | `acc = {0}` | w |  |
| 52 | `acc = self.{0}` | f |  |
| 53 | `acc = [{0}]` | g |  |
| 54 | `acc = partner.{0}` | p |  |
| 55 | `acc = random()` | — |  |
| 56 | `self.{0} = acc` | f |  |
| 57 | `[{0}] = acc` | g |  |
| 58 | `partner.{0} = acc` | p |  |
| 59 | `self.{0} += acc` | f |  |
| 5A | `[{0}] += acc` | g |  |
| 5B | `partner.{0} += acc` | p |  |
| 5C | `self.{0} -= acc` | f |  |
| 5D | `[{0}] -= acc` | g |  |
| 5E | `partner.{0} -= acc` | p |  |
| 5F | `self.{0} &= acc` | f |  |
| 60 | `[{0}] &= acc` | g |  |
| 61 | `partner.{0} &= acc` | p |  |
| 62 | `self.{0} |= acc` | f |  |
| 63 | `[{0}] |= acc` | g |  |
| 64 | `partner.{0} |= acc` | p |  |
| 65 | `self.{0} ^= acc` | f |  |
| 66 | `[{0}] ^= acc` | g |  |
| 67 | `partner.{0} ^= acc` | p |  |
| 68 | `if acc >=u {0} goto L` | w | ветка |
| 69 | `if acc >=u self.{0} goto L` | f | ветка |
| 6A | `if acc >=u [{0}] goto L` | g | ветка |
| 6B | `if acc >=u partner.{0} goto L` | p | ветка |
| 6C | `if acc >=u random() goto L` | — | ветка |
| 6D | `if acc <u {0} goto L` | w | ветка |
| 6E | `if acc <u self.{0} goto L` | f | ветка |
| 6F | `if acc <u [{0}] goto L` | g | ветка |
| 70 | `if acc <u partner.{0} goto L` | p | ветка |
| 71 | `if acc <u random() goto L` | — | ветка |
| 72 | `if acc == {0} goto L` | w | ветка |
| 73 | `if acc == self.{0} goto L` | f | ветка |
| 74 | `if acc == [{0}] goto L` | g | ветка |
| 75 | `if acc == partner.{0} goto L` | p | ветка |
| 76 | `if acc == random() goto L` | — | ветка |
| 77 | `if acc != {0} goto L` | w | ветка |
| 78 | `if acc != self.{0} goto L` | f | ветка |
| 79 | `if acc != [{0}] goto L` | g | ветка |
| 7A | `if acc != partner.{0} goto L` | p | ветка |
| 7B | `if acc != random() goto L` | — | ветка |
| 7C | `if acc >=s {0} goto L` | ws | ветка |
| 7D | `if acc >=s self.{0} goto L` | f | ветка |
| 7E | `if acc >=s [{0}] goto L` | g | ветка |
| 7F | `if acc >=s partner.{0} goto L` | p | ветка |
| 80 | `if acc >=s random() goto L` | — | ветка |
| 81 | `if acc <s {0} goto L` | ws | ветка |
| 82 | `if acc <s self.{0} goto L` | f | ветка |
| 83 | `if acc <s [{0}] goto L` | g | ветка |
| 84 | `if acc <s partner.{0} goto L` | p | ветка |
| 85 | `if acc <s random() goto L` | — | ветка |
| 86 | `if acc == {0} call L` | w | ветка-вызов |
| 87 | `if acc == self.{0} call L` | f | ветка-вызов |
| 88 | `if acc == [{0}] call L` | g | ветка-вызов |
| 89 | `if acc == partner.{0} call L` | p | ветка-вызов |
| 8B | `if acc != {0} call L` | w | ветка-вызов |
| 8C | `if acc != self.{0} call L` | f | ветка-вызов |
| 8D | `if acc != [{0}] call L` | g | ветка-вызов |
| 8E | `if acc != partner.{0} call L` | p | ветка-вызов |
| 8F | `if acc != random() call L` | — | ветка-вызов |
| 90 | `self.{0} +=hflip acc` | f |  |
| 91 | `[{0}] +=hflip acc` | g |  |
| 92 | `partner.{0} +=hflip acc` | p |  |
| 93 | `self.{0} -=hflip acc` | f |  |
| 94 | `[{0}] -=hflip acc` | g |  |
| 95 | `partner.{0} -=hflip acc` | p |  |
| 96 | `set_partner acc` | — |  |
| 97 | `acc = bit({1} & {0})` | m w |  |
| 98 | `acc = bit(self.{1} & {0})` | m f |  |
| 99 | `acc = bit([{1}] & {0})` | m g |  |
| 9A | `acc = bit(partner.{1} & {0})` | m p |  |
| 9B | `acc = random()&1` | — |  |
| 9C | `self.{1} = setbit(self.{1}, {0}, acc)` | m f |  |
| 9D | `[{1}] = setbit([{1}], {0}, acc)` | m g |  |
| 9E | `partner.{1} = setbit(partner.{1}, {0}, acc)` | m p |  |
| A0 | `[{1}] &= (acc ? {0} : 0)` | m g |  |
| A3 | `[{1}] |= (acc ? {0} : 0)` | m g |  |
| A4 | `partner.{1} |= (acc ? {0} : 0)` | m p |  |
| A5 | `self.{1} ^= (acc ? {0} : 0)` | m f |  |
| A7 | `partner.{1} ^= (acc ? {0} : 0)` | m p |  |
| A8 | `if acc == bit({1} & {0}) goto L` | m w | ветка |
| A9 | `if acc == bit(self.{1} & {0}) goto L` | m f | ветка |
| AA | `if acc == bit([{1}] & {0}) goto L` | m g | ветка |
| AB | `if acc == bit(partner.{1} & {0}) goto L` | m p | ветка |
| AC | `if acc == random()&1 goto L` | — | ветка |
| AD | `if acc != bit({1} & {0}) goto L` | m w | ветка |
| AE | `if acc != bit(self.{1} & {0}) goto L` | m f | ветка |
| AF | `if acc != bit([{1}] & {0}) goto L` | m g | ветка |
| B0 | `if acc != bit(partner.{1} & {0}) goto L` | m p | ветка |
| B1 | `if acc != random()&1 goto L` | — | ветка |
| B2 | `if acc == bit({1} & {0}) call L` | m w | ветка-вызов |
| B3 | `if acc == bit(self.{1} & {0}) call L` | m f | ветка-вызов |
| B4 | `if acc == bit([{1}] & {0}) call L` | m g | ветка-вызов |
| B5 | `if acc == bit(partner.{1} & {0}) call L` | m p | ветка-вызов |
| B6 | `if acc == random()&1 call L` | — | ветка-вызов |
| B7 | `if acc != bit({1} & {0}) call L` | m w | ветка-вызов |
| B8 | `if acc != bit(self.{1} & {0}) call L` | m f | ветка-вызов |
| B9 | `if acc != bit([{1}] & {0}) call L` | m g | ветка-вызов |
| BA | `if acc != bit(partner.{1} & {0}) call L` | m p | ветка-вызов |
| BB | `if acc != random()&1 call L` | — | ветка-вызов |
| BC | `self.{0} = (acc <<= 8)` | f |  |
| BD | `[{0}] = (acc <<= 8)` | g |  |
| BE | `partner.{0} = (acc <<= 8)` | p |  |
| BF | `if scan_up_vik(f={0}) goto L` | b | ветка |
| C0 | `if scan_c0(f={0}) goto L` | b | ветка |
| C1 | `if scan_x_vik_fwd(f={0}) goto L` | b | ветка |
| C2 | `if scan_side_vik({0}) goto L` | b | ветка |
| C3 | `if !scan_up_vik(f={0}) goto L` | b | ветка |
| C4 | `if !scan_down_vik(f={0}) goto L` | b | ветка |
| C5 | `if !scan_x_vik_fwd(f={0}) goto L` | b | ветка |
| C6 | `if !scan_x_vik_back(f={0}) goto L` | b | ветка |
| C7 | `spawn_rec[+0] = acc` | — |  |
| C8 | `spawn_rec[+2] = acc` | — |  |
| C9 | `spawn_rec[+A] = acc &= 0xCDFF` | — |  |
| CA | `spawn_rec[+C] = acc` | — |  |
| CB | `cmdq_push(4) #CB` | — |  |
| CD | `if in_viewport(partner) goto L` | — | ветка |
| CE | `if !in_viewport(self) goto L` | — | ветка |
| CF | `if !in_viewport(partner) goto L` | — | ветка |
| D0 | `if search_vik_d0(f={0}) goto L` | b | ветка |
| D1 | `search_vik_down(f={0}) goto L` | b | ветка |
| D2 | `pw_chars = password[level]` | — |  |
| D3 | `level_load = find_password(pw)` | — |  |
| D5 | `music_start {0}` | r |  |
| D7 | `sfx_stop_slots({0}) pad {1},{2}` | b r r |  |

### Высказывания каналов

V = значение канала: литерал, `self.f`, `[g]`, `partner.f`, `random()`, `ch5`, `ub6(XX)`, `ub7(XXXX)`;
a, b, l = цели канала: `self.f`, `[g]`, `partner.f`, `drop`.

| op | высказывание | значение |
|---|---|---|
| 14 | `spawn(t=TT, x=V, y=V, pool=V, fl=V)` | создать объект класса TT в x,y (sub_14f59 -> sub_13809) |
| 15 | `a, b = delta(active_vik)` | a,b = позиция относительно активного викинга (sub_150fc) |
| 16 | `a, b = delta(partner)` | a,b = дельта позиции до партнёра, x затем y (sub_15106) |
| 26 | `a, b = quad(x, y)` | a,b = x >> 4, y >> 4: колонка/строка тайла мировых x,y (sub_14edd) |
| 27 | `l = tile_type(x, y)` | l = тип коллизии тайла в x,y (sub_141a7) |
| 28 | `a, b = cell8(x, y)` | a,b = (x & ~15) | 8, (y & ~15) | 8: центр 16-px тайла (sub_14f27) |
| 29 | `tile[x,y] = v` | записать ячейку карты и пометить её грязной (sub_141e0 + sub_13fc2) |
| 2A | `tile[x,y] = hi10 | v` | сохранить верхние 6 бит ячейки, заменить младшие 10 (индекс тайла); dirty |
| 2B | `tile[x,y] = lo | swap(v)` | сохранить младшие 10 бит, заменить верхние 6 флагов на v байт-перестроенным (<< 2 & 0xFC00); без пометки dirty |
| 34 | `a, b = delta(nearest_vik)` | ближайший из трёх викингов по манхэттенскому расстоянию, затем как 0x16 (sub_150b5) |
| 41 | `text(id=V, edge=V, x=V, y=V)` | показать текст id в окне в x,y (sub_1242e) |
| 44 | `text_menu(id=V, edge=V, x=V, y=V)` | меню-вариант 0x41 |
| 45 | `cmdq_push(0xA, id=V, x=V, y=V)` | вариант показа текста: тип записи командного буфера 0xA (sub_12634) |
| 48 | `vel_to(x=V, y=V)` | скорость x/y = дельта до x,y; слово anim-таблицы = 0x100 (sub_14fec) |
| 49 | `if probe_at(TT, x=V, y=V) goto L` | поиск объекта в x,y с фильтром TT (sub_1589b), ветвление по результату |
| 4A | `if probe_at2(TT, x=V, y=V) goto L` | то же через второй слот диспетча (sub_14fc8) |
| 50 | `cmdq_push(8, x=V, y=V, p=V)` | позиция текста: тип записи командного буфера 8 (sub_126a9) |
| D4 | `aim(x=V, y=V, thr=N)` | скорость x/y = направление к x,y, порог N (sub_1531c) |

### Свёрнутые формы

* `self.f = X`, `[g] += X`, `if X == Y goto L` … — `acc = X`, свёрнутый в следующее высказывание (LVD_LANGUAGE.ru.md, Высказывания).
* `switch X:` / `select X:` с `N -> L` cases — прогоны compare-and-branch с загрузкой из поля / загрузкой литерала.
* `say partner=P dy=±N cmd=X id=ID edge=E` — семи-высказывательная идиома speech-bubble.
* `if X & M goto L` / `if !(X & M) goto L` — `acc = bit(1 & 0x1#00)` + ветка bit-test `if acc == / != bit(X & M)`; `if bit(X & M) == 0 goto L` / `!= 0` — то же с `acc = bit(0 & 0x1#00)` (четыре написания, четыре пары опкодов); формы `call` так же.
* `if same_facing(partner) goto L` / `if !same_facing(partner) goto L` — `acc = bit(self.flags & 0x40)` + `if acc == / != bit(partner.flags & 0x40)`.
* `if A & B == A goto L` / `!= A` — `[0206] = A`, `[0206] &= B`, `if A == / != [0206] goto L`: каждый бит A (не) выставлен в B (слова switch против пула).
* `hurt partner event=K amount=A facing` — `partner.event = K`, `partner.event_arg = A`, `partner.event_arg = setbit(partner.event_arg, 0x8000, bit(self.flags & 0x40))`.
* `anim_by_viking erik=A, baleog=B, olaf=C goto L [fallthrough]` — `select self.anim_idx: 0 -> b, 2 -> c`, `anim A`, `goto L`, затем состояния `b: anim B; goto L` и `c: anim C; goto L` (или `anim C` с провалом); два боковых состояния пишет компилятор.
* `loop X:` — состояние, у которого последнее высказывание — `goto X`; заголовок подразумевает его.
* `sfx NAME vol V` (op 02: слово V<<8 | последовательность — PC играет младший байт, V — байт громкости консоли) и `sfx_stop NAME` (op 04); NAME — словарное имя `sfx` последовательности или её номер; anim-команда `sfx NAME vol V` использует те же имена.
* `func NAME:` с внутренними метками `  NAME:`; `call F(self.f = N, [g] = N, acc = X)` — Функции.

## Anim-код

Под заголовком `anim NAME:`. Списки несут одно значение на sub-sprite (masked: на каждый совпадающий).

| cmd | высказывание | операнды | значение |
|---|---|---|---|
| 00 | `frame += N` | 1 байт | продвинуть каждый (masked: совпадающий) sub-sprite на N кадров (data offset += N*72) |
| 01 | `frame N, N, …` | байт на sub-sprite | кадры sub-sprite: data offset = база + N*72, один N на sub-sprite (masked: на каждый совпадающий) |
| 02 | `sfx N vol V` | 2 байта | играть последовательность N; V — байт громкости консоли (PC читает только N) |
| 03 | `goto L` | метка (слово) | прыжок |
| 04 | `skip N` | 1 байт | один мёртвый байт |
| 05 | `call L` | метка (слово) | запустить другой поток; его `return` вернётся сюда |
| 06 | `return` | — | назад к continuation последнего `call` |
| 07 | `dx ±N` | 1 знаковый байт | masked: sub-sprite x += N; unmasked: скорость x объекта += N пикселей |
| 08 | `x ±N, ±N, …` | знаковое слово на sub-sprite | sub-sprite x = x объекта + N, один на sub-sprite (знаковый) |
| 09 | `dy ±N` | 1 знаковый байт | masked: sub-sprite y += N; unmasked: скорость y объекта += N пикселей |
| 0A | `y ±N, ±N, …` | знаковое слово на sub-sprite | sub-sprite y = y объекта + N, один на sub-sprite (знаковый) |
| 0B | `int3` | — | INT 3 (ничего) |
| 0C | `pal N, N, …` | байт на sub-sprite | биты цветовой банки флагов спрайта: (N << 3) & 0x70, один N на sub-sprite (masked: под гейтом) |
| 0D | `mask N` | 1 байт | маска класса sub-sprite на остаток этого кадра (0 = все) |
| 0E | `yield` | — | конец кадра; следующий тик продолжается здесь |
| 0F | `wait N` | 1 байт | конец кадра на N тиков |
| 10 | `flip_x` | — | XOR 0x200 (flip x) на флаги sub-sprite |
| 11 | `flip_y` | — | XOR 0x400 (flip y) |
| 12 | `flip_xy` | — | XOR 0x600 (оба) |
| 13 | `class N, N, …` | байт на sub-sprite | задать классы sub-sprite, один на sub-sprite (masked: на каждый совпадающий) |
| 14 | `sprite N` | 1 байт | распаковать образ N банки в буфер sub-sprite (пропускается, когда N текущий) |
| 15 | `type N` | 1 байт | тип спрайта (биты рендера) и число полос из таблицы типов |
| 16 | `skip N #16` | 1 байт | один мёртвый байт (команда 16, то же, что 04) |
| 17 | `bank 0xNNNN` | слово | банке спрайтов = id чанка N |
| 18 | `hide` | — | OR 0x4000 на флаги sub-sprite: не рисуется (каждый проход отрисовки пропускает flags & 0x6000) |
| 19 | `show` | — | AND 0x9FFF: снова рисуется |
| 1A | `stop` | — | anim завершается (anim pc = FFFF) |

## Палитры

Под заголовком `palette NAME:`: `rgb r, g, b` на цвет (6-битные значения DAC), блок, который копирует высказывание op 13 d9.
