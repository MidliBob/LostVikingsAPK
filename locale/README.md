**English** | [Русский](README.ru.md)

# Localization (`locale/`)

Each `locale/<code>.json` is this project's own translation of the game's PC
texts. The generator
[../tools/assets/build_locale_builtin.py](../tools/assets/build_locale_builtin.py)
compiles every file in this directory together with `exe_static.bin` and the
glyph caches into `src/sdl/app/locale_builtin.inc`, which the game binary
carries and the engine registers ([../src/sdl/app/locale.cpp](../src/sdl/app/locale.cpp)).
Nothing else is read: no Blizzard files, no ROM images, no content pack, no
Pillow — standard library only.

## The file

```json
{
  "code": "ru",
  "name": "Русский",
  "license": "GPL-3.0-or-later",
  "source": "en",
  "pc": {
    "0": "ГДЕ МЫ?",
    "...": "..."
  }
}
```

- `code` — the language code (1–8 letters, digits, dashes); it names the bank
  the LANGUAGE menu shows and selects.
- `name` — the language's own name, for display.
- `license` / `source` — the translation's terms and what it was translated
  from.

## Rules

The generator refuses a file that breaks any of them — with a clear message,
writing nothing:

- `pc` covers exactly the indices `"0"`.."389" — the 390 texts of the EXE
  table — every value a string.
- Only 6 and 257 may be empty (the blank under NO/YES and the title's blank
  line); every other string is non-empty.
- No line breaks: every value stays on one line.
- Uppercase only — no lowercase letters (the game draws in uppercase, as the
  original did).
- Every character needs a glyph in the cache the language uses:
  `tools/assets/ps2p_glyphs.json` for the 8×8 codes,
  `tools/assets/unifont16_glyphs.json` for CJK codes.
- Raw strings (4, 5, 6 and the menu/signature words 255..272) are drawn at
  fixed cells: 255..272, 257 aside, stay single lines of at most 24
  characters.
- Optional `"extra": {"<index ≥ 390>": "..."}` — scene lines beyond the EXE
  table (the Genesis interludes); the generator supports them as the bank's
  XTRA trailer. `ru.json` does not use them: those lines exist only with the
  console content (the ROM images), so the built-in translation does not
  carry them yet.

## Adding or changing a translation

1. Extract the English source texts (from `exe_static.bin`; `DATA.DAT` is not
   needed):

   ```sh
   python3 tools/assets/texts_exe.py extract -o texts.json
   ```

2. Edit `locale/<code>.json` — translate every string, keep the rules above.

3. If your strings bring characters the glyph cache does not have yet, refresh
   the cache:

   ```sh
   python3 tools/assets/ps2p_glyphs.py
   ```

   Pillow is needed only for this step (the script reads `locale/*.json`, the
   existing cache and, optionally, `tools/assets/bac_lv_locale.json`); the
   rest of the pipeline runs without it.

4. Regenerate the bank and commit both files:

   ```sh
   make locale-bank        # -> src/sdl/app/locale_builtin.inc
   ```

   Commit the JSON **and** the `.inc`.

5. Check the currency (what CI runs):

   ```sh
   make locale-check       # = python3 tools/assets/build_locale_builtin.py --check
   ```

6. Tests (no game data; CI runs all three):

   ```sh
   python3 tests/test_locale_translation.py
   python3 tests/test_locale_builtin.py
   python3 tests/test_locale_audit.py
   ```

## The optional local audit

`make locale-audit`
(`python3 tools/assets/locale_audit.py --lang ru`) checks the translation
read-only, without ever modifying it: the structural rules above, plus — when
`content/bac_lv_locale.json` exists (the official Blizzard Arcade Collection
Russian, extracted locally; it is **not** part of the repository) — a
comparison of every index the reference carries: digits and quoted key tokens
must match, and the strings are compared by similarity. Stylistic differences
raise review flags, not errors. The reference text is never copied into the
translation.

The report goes to `content/locale_audit/ru.md`; `content/` is git-ignored, so
neither the reference nor the report is committed. Flags: `--reference <file>`
(the default is `content/bac_lv_locale.json` when it exists, else the
comparison is skipped with a notice), `--report <file>` (`-` prints to stdout),
`--require-reference` (fail without a usable reference), `--strict` (review
flags become errors).

## How the built-in bank works in the game

- The engine builds the language table at start-up
  ([../src/sdl/app/locale.cpp](../src/sdl/app/locale.cpp)): slot 0 is the
  English original (`LANGUAGE` → EN, no bank — its path is byte-identical to
  the original's); external banks from the content pack (chunk ids 0x300+)
  come next; the built-in banks are registered after them **only when no
  external bank carries the same code** — an external bank of the same code
  wins, no duplicate row.
- So F1 → LANGUAGE → RU works with no content pack, no BAC and no ROMs: the
  ru bank lives inside the binary (the start-up log says `ru(builtin)`). The
  twelve Blizzard languages stay optional external banks built from the
  content pack.
- LANGUAGE is the game's own text; INTERFACE / `ui_lang=0/1` is separate —
  the overlay's language (menu lines, toasts), and it never touches the game
  text.

## License and origin

The translations are this project's own work: `ru.json` was written from the
English strings of `exe_static.bin` and cross-checked against a local official
Russian reference from the Blizzard Arcade Collection (the reference stays
local — it is not in the repository and its text is never copied into the
translation). Each file's `license` field says its terms; `ru.json` is
GPL-3.0-or-later. The 18 Genesis interlude lines (the optional `extra` table,
indices ≥ 390) are not in the built-in translation yet: they exist only with
the console content.
