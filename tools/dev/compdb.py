#!/usr/bin/env python3
"""compile_commands.json from make's own dry run.

`make -B -n -k <variables>` prints every compile line of a configuration without running
anything; each line that compiles one source (`-c ... -o <object> <source>`) becomes an entry.
clangd and clang-tidy read the file from the repository root.

    python3 tools/dev/compdb.py [make variables...]     e.g. TEST=1 HEADLESS=1 CXX=clang++

or `make compdb` with the build's own variables. The entries are the lines of that one
configuration: run it again after switching between the game and test mode.
"""
import json
import os
import shlex
import subprocess
import sys


def main():
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    dry = subprocess.run(['make', '-B', '-n', '-k'] + sys.argv[1:], cwd=root, capture_output=True, text=True)
    entries = []
    for line in dry.stdout.splitlines():
        try:
            argv = shlex.split(line)
        except ValueError:
            continue
        if '-c' not in argv or '-o' not in argv or not argv[-1].endswith(('.cpp', '.c')):
            continue
        entries.append({'directory': root, 'file': argv[-1], 'arguments': argv})
    if not entries:
        sys.exit('compdb: make printed no compile lines:\n' + dry.stderr[-2000:])
    with open(os.path.join(root, 'compile_commands.json'), 'w') as f:
        json.dump(entries, f, indent=1)
        f.write('\n')
    print(f'compile_commands.json: {len(entries)} entries')


if __name__ == '__main__':
    main()
