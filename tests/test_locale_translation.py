#!/usr/bin/env python3
"""Unit tests of the repository's own Russian translation, locale/ru.json — no game data, no BAC:
the file's shape, its strings against the Press Start 2P glyph cache (tools/assets/ps2p_glyphs.json)
and against the English source texts of exe_static.bin (tools/assets/texts_exe.py).

    python3 tests/test_locale_translation.py

Runs on Windows and Linux, standard library only."""
import json
import os
import re
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools', 'assets'))
import texts_exe  # noqa: E402

RU = os.path.join(ROOT, 'locale', 'ru.json')
GLYPHS = os.path.join(ROOT, 'tools', 'assets', 'ps2p_glyphs.json')
# a quoted key token ('S', 'TAB', 'CTRL', ...): no space inside, and the opening quote is never
# glued to a letter — a contraction like THAT'S has no closing quote, so it cannot match
TOKEN = re.compile(r"'([^'\s]+)'")
DIGITS = re.compile(r'\d+')
RAW = (4, 5, 6)                      # drawn by cmd 0x0A at fixed cells — raw like the originals
MENU = range(255, 273)               # the title/options words at fixed cells; 257 is the blank line
MAX_RAW_LEN = 24                     # the longest menu word the fixed cells carry


def load(path):
    with open(path, encoding='utf-8') as f:
        return json.load(f)


def check_shape(doc):
    """The file itself: language code, license, source."""
    assert doc['code'] == 'ru', f"code is {doc['code']!r}, expected 'ru'"
    assert doc['license'], 'license is empty'
    assert doc['source'] == 'en', f"source is {doc['source']!r}, expected 'en'"
    pc = doc['pc']
    missing = [str(i) for i in range(390) if str(i) not in pc]
    extra = sorted(set(pc) - {str(i) for i in range(390)})
    assert not missing and not extra, f'pc keys must be exactly 0..389: missing {missing}, extra {extra}'


def check_values(doc, glyphs):
    """The strings: types, the empty trio, style, glyph coverage."""
    pc = doc['pc']
    for i in range(390):
        s = pc[str(i)]
        assert isinstance(s, str), f'pc[{i}] is not a string'
        empty = i in (6, 257)
        assert bool(s) != empty, f"pc[{i}] must be {'empty' if empty else 'non-empty'}, got {s!r}"
        if not s:
            continue
        assert '\n' not in s and '\r' not in s, f'pc[{i}] has a line break'
        assert s == s.strip(), f'pc[{i}] has leading/trailing spaces'
        lower = [c for c in s if c.islower()]
        assert not lower, f'pc[{i}] has lowercase letters {lower}'
        for c in s:
            assert c in glyphs or c == ' ', f"pc[{i}] uses {c!r} with no glyph in the cache"


def check_tokens(doc, en):
    """The translation against the English source of exe_static.bin. The raw indices (4/5/6 and
    255..272) are truncated or special there — their tokens are not comparable; the menu words
    only have to stay a single short line."""
    pc = doc['pc']
    for i in range(390):
        s = pc[str(i)]
        if i in RAW or i in MENU:
            continue
        assert TOKEN.findall(en[i]) == TOKEN.findall(s), \
            f'pc[{i}] quoted tokens {TOKEN.findall(s)} differ from the English {TOKEN.findall(en[i])}'
        assert DIGITS.findall(en[i]) == DIGITS.findall(s), \
            f'pc[{i}] digits {DIGITS.findall(s)} differ from the English {DIGITS.findall(en[i])}'
    assert pc['4'] and pc['5'], 'the raw NO/YES pair (pc[4]/pc[5]) must be translated'
    assert pc['6'] == '', 'pc[6] (the blank under NO/YES) must stay empty'
    for i in MENU:
        if i == 257:
            continue
        s = pc[str(i)]
        assert '\n' not in s and '\r' not in s, f'pc[{i}] must be a single line for the fixed cells'
        assert len(s) <= MAX_RAW_LEN, f'pc[{i}] is {len(s)} chars, over the {MAX_RAW_LEN} the cells carry'


class LocaleTranslationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        assert os.path.exists(RU), 'locale/ru.json is missing'
        cls.doc = load(RU)                      # invalid JSON raises here — a failure, not a crash
        cls.glyphs = load(GLYPHS)
        cls.en = {e['i']: e['text'] for e in texts_exe.extract(texts_exe.load_image())['entries']}

    def test_file_shape(self):
        check_shape(self.doc)

    def test_values_and_glyphs(self):
        check_values(self.doc, self.glyphs)

    def test_tokens_match_the_english_source(self):
        check_tokens(self.doc, self.en)


if __name__ == '__main__':
    unittest.main()