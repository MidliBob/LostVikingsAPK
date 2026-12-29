#!/usr/bin/env python3
"""The Android build compiles the game's sources: the lists in
android/app/jni/src/CMakeLists.txt must be the Makefile's game build's
CXX_SRCS / C_SRCS (the default build: no TEST, no HEADLESS, no NOGENCODE),
the MT-32 and Nuked-SC55 groups must be exactly their directories' sources
plus their bridges, and every listed file must exist.

The Makefile side is read by make itself — a temporary print target, so the
test sees the lists as the build sees them, variables and conditionals and
all — with TEST/HEADLESS/NOGENCODE cleared from the environment. Needs make
(CI has it; on Windows run this under MSYS2 bash, PATH=/mingw64/bin:$PATH).
No game data, no content/ — any cwd.

    python3 tests/test_android_sources.py
"""
import os
import re
import shutil
import subprocess
import sys
import unittest

TESTS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(TESTS_DIR)
CMAKE_FILE = os.path.join(REPO_ROOT, 'android', 'app', 'jni', 'src', 'CMakeLists.txt')
MT32_DIR = 'src/sdl/third_party/mt32emu/'
MT32_BRIDGE = 'src/sdl/v2_mt32.cpp'
SC55_DIR = 'src/sdl/third_party/nuked_sc55/'
# The variables that would switch make to another build's lists.
BUILD_VARS = ('TEST', 'HEADLESS', 'NOGENCODE')


def make_game_lists():
    """The game build's CXX_SRCS and C_SRCS, as make expands them."""
    make = shutil.which('make')
    if make is None:
        raise RuntimeError(
            'make not found on PATH — the Android source lists are read from the '
            'Makefile by make itself; on Windows run this test under MSYS2 bash '
            '(PATH=/mingw64/bin:$PATH), on Linux make ships with the build tools.')
    env = {k: v for k, v in os.environ.items() if k not in BUILD_VARS}
    proc = subprocess.run(
        [make, '--no-print-directory',
         '--eval=print-v2-src: ; @echo "CXX:$(CXX_SRCS)"; echo "C:$(C_SRCS)"',
         'print-v2-src'],
        cwd=REPO_ROOT, env=env, capture_output=True,
        encoding='utf-8', errors='replace', timeout=120)
    if proc.returncode != 0:
        raise RuntimeError('make failed (exit %d):\n%s' % (proc.returncode, proc.stderr.strip()))
    lists = {}
    for line in proc.stdout.splitlines():
        if line.startswith('CXX:'):
            lists['cxx'] = line[len('CXX:'):].split()
        elif line.startswith('C:'):
            lists['c'] = line[len('C:'):].split()
    missing = [name for name, key in (('CXX_SRCS', 'cxx'), ('C_SRCS', 'c')) if not lists.get(key)]
    if missing:
        raise RuntimeError('make printed no %s list' % ', '.join(missing))
    return lists['cxx'], lists['c']


def cmake_blocks(text):
    """The set(NAME ...) blocks of a CMakeLists.txt: name -> source paths."""
    text = re.sub(r'#[^\n]*', '', text)
    blocks = {}
    # Multi-line blocks: set(NAME \n  item \n  item \n) — up to the first line that is just ')'.
    for m in re.finditer(r'(?m)^[ \t]*set\(\s*(\w+)[ \t]*\n(.*?)^[ \t]*\)', text, re.S):
        blocks[m.group(1)] = m.group(2).split()
    # Single-line blocks: set(NAME item item).
    for m in re.finditer(r'(?m)^[ \t]*set\(\s*(\w+)[ \t]+([^()\n]*?)\)[ \t]*$', text):
        blocks.setdefault(m.group(1), m.group(2).split())
    return blocks


def diff_message(name, make_list, cmake_list):
    """What differs between a Makefile list and its CMake counterpart."""
    make_set, cmake_set = set(make_list), set(cmake_list)
    only_make = sorted(make_set - cmake_set)
    only_cmake = sorted(cmake_set - make_set)
    return ('%s differs from the Makefile\'s list:\n'
            '  Makefile-only: %s\n'
            '  CMake-only:    %s' % (name, ', '.join(only_make), ', '.join(only_cmake)))


class AndroidSourcesTest(unittest.TestCase):
    """The CMake lists of the Android build against the Makefile's game build."""

    @classmethod
    def setUpClass(cls):
        cls.make_cxx, cls.make_c = make_game_lists()
        if not os.path.isfile(CMAKE_FILE):
            raise RuntimeError('no %s' % CMAKE_FILE)
        with open(CMAKE_FILE, encoding='utf-8') as fh:
            cls.blocks = cmake_blocks(fh.read())

    def block(self, name):
        items = self.blocks.get(name)
        self.assertIsNotNone(items, 'no set(%s) block in android/app/jni/src/CMakeLists.txt' % name)
        self.assertEqual(len(items), len(set(items)), 'set(%s) lists a source twice' % name)
        return items

    def test_cxx_and_c_lists_match_the_makefile(self):
        # Each pair as a set (order aside), no duplicates on either side.
        for name, make_list in (('V2_GAME_CXX_SOURCES', self.make_cxx),
                                ('V2_GAME_C_SOURCES', self.make_c)):
            cmake_list = self.block(name)
            self.assertEqual(len(make_list), len(set(make_list)),
                             "the Makefile's list behind %s holds a source twice" % name)
            if set(cmake_list) != set(make_list):
                self.fail(diff_message(name, make_list, cmake_list))

    def test_mt32_group_is_the_directory_plus_its_bridge(self):
        expected = {s for s in self.make_cxx if s.startswith(MT32_DIR)} | {MT32_BRIDGE}
        items = self.block('V2_MT32_SOURCES')
        if set(items) != expected:
            self.fail(diff_message('V2_MT32_SOURCES', sorted(expected), items))

    def test_sc55_group_is_the_directory(self):
        expected = {s for s in self.make_cxx if s.startswith(SC55_DIR)}
        items = self.block('V2_SC55_SOURCES')
        if set(items) != expected:
            self.fail(diff_message('V2_SC55_SOURCES', sorted(expected), items))

    def test_every_listed_file_exists(self):
        missing = []
        for name in ('V2_GAME_CXX_SOURCES', 'V2_GAME_C_SOURCES', 'V2_MT32_SOURCES', 'V2_SC55_SOURCES'):
            for src in self.blocks.get(name, []):
                if not os.path.isfile(os.path.join(REPO_ROOT, src)):
                    missing.append('%s (in %s)' % (src, name))
        if missing:
            self.fail('listed files not on disk:\n  ' + '\n  '.join(missing))


if __name__ == '__main__':
    if shutil.which('make') is None:
        sys.stderr.write('test_android_sources.py: make not found on PATH — the Android '
                         'source lists are read from the Makefile by make itself; on Windows '
                         'run this test under MSYS2 bash (PATH=/mingw64/bin:$PATH), on Linux '
                         'make ships with the build tools.\n')
        sys.exit(1)
    unittest.main()