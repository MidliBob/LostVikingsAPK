[English](TEMPLATE_RECORD_FORMAT.md) | **Русский**

# Формат template-записи (0x15 байт) — дескриптор object/anim

Источник истины: `v2_obj_template_init_13e52` (spawn-side reader, байт за байтом
против orig eips 0x3E52..0x3F2A) и место anim-switch (`v2_vm.cpp:17559`).
Записи лежат в начале шести template-чанков (0x1C1..0x1C6);
`template_index * 0x15` адресует запись.

| offset | размер | поле | потребитель |
|--------|--------|------|-------------|
| +0  | word | id sprite-чанка (через lookup `sub_12f82` → OBJ_SPRITE_BASE; сбой CF прерывает spawn) | spawn |
| +2  | byte | число sub-sprite (младшие 7 бит) \| 0x80 = флаг «big pool» (spawn_pool_sel += 2) | spawn |
| +3  | word | код-указатель P | spawn ставит `OBJ_PC = P + 3`; anim-switch ставит `OBJ_PC = P` |
| +5  | word | (spawn не читает — сторона anim-VM, TBD) | anim |
| +7  | word | OBJ_RES_HANDLE | spawn |
| +9  | byte | OBJ_WIDTH | spawn |
| +A  | byte | OBJ_HEIGHT | spawn |
| +B  | word | OBJ_RES_COST | spawn |
| +D  | word | OBJ_STATE_IDX | spawn |
| +F  | word | OBJ_CLASS_BITS | spawn |
| +11 | word | кламп OBJ_VEL_X_MAX | spawn |
| +13 | word | кламп OBJ_VEL_Y_MAX | spawn |

## Асимметрия P / P+3 (почему каждый скрипт «начинается» с прыжка)

Слово на +3 указывает на 3-байтовую инструкцию `03 xx xx` (JMP) — это
*anim redirect* записи. Переключение анимации прыгает ЧЕРЕЗ него
(`OBJ_PC = P`, прыжок выполняется, попадая туда, где живёт поведение этой
записи), тогда как новый spawn пропускает его (`OBJ_PC = P + 3`), попадая
в код сразу ПОСЛЕ redirect — это spawn-time constructor path. Одна запись
поэтому несёт две точки входа, делящие один адрес: `P` (anim entry, через
прыжок) и `P+3` (spawn entry).

Следствие для дизассемблера: и `P`, и `P+3` — корни; граница таблицы записей
не требует явного счётчика — записи упоминаются spawn-таблицами (+8 поле),
операндами op_14 и anim-switch, всё обходимо.