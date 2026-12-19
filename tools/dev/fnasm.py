#!/usr/bin/env python3
"""Function-by-function comparison of the compiler's output before and after a change.

A refactoring that only moves code — a function into another file, a declaration into a header, a
`static` dropped so that another file can call the function — must leave the machine code of every
function as it was. The replays show that the game still behaves; this shows that nothing was
compiled differently, and names the function where something was.

    python3 tools/dev/fnasm.py snap before.json.gz [make variables...]
    ... the change ...
    python3 tools/dev/fnasm.py snap after.json.gz  [make variables...]
    python3 tools/dev/fnasm.py diff before.json.gz after.json.gz [--show NAME]

`snap` takes the compile lines of the configuration from make's dry run (`make -B -n -k` with the
variables given: TEST=1, HEADLESS=1, CXX=clang++ ...), compiles every source of the project's own
code to assembly — `-S -O0 -g0 -fno-exceptions -fno-pic`, to a pipe: nothing is written to the tree —
and stores the text of each function and data object, normalised so that it does not depend on where
in which file the function stands:
  - the compiler's numbered local labels (.LBB3_7, .Ltmp41, .LJTI3_0, .Lfunc_end3 ...) are
    renumbered in the order they appear in the function;
  - a string literal's label (.L.str.57) is replaced by the literal, a constant pool label
    (.LCPI3_0) and a jump table (.LJTI3_0) by their contents, the exception table of the function
    is attached to it;
  - the internal-linkage mark of a mangled name (_ZL...) is dropped, so a function or variable that
    lost its `static` compares equal.
Exceptions and position-independent code are off for the comparison because both make a caller's
code depend on what the compiler knows about the callee, not on the caller's source: a call to a
function whose body it has not yet seen (another file's, or a static one emitted later) is wrapped
for unwinding where the same call to a body already proven non-throwing is plain, and an external
variable is reached through the GOT where a file's own is addressed directly. The code path that
runs is the same either way; without the two options the text is, too.
`--opt=-O2` compares optimised code instead (what the helpers of a header inline to); `--gen` adds
the generated executors (minutes and gigabytes: they are 1.5 million lines — FNASM_JOBS=2 keeps the
compiles from running six at a time).

`diff` lists the functions and objects that exist on one side only and those whose text differs,
and exits 1 if there are any. A function that uses __LINE__ (assert) differs when lines move: that
is expected and is reported like any other difference.

clang only: the label conventions are its own.
"""
import concurrent.futures
import gzip
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

NUMBERED = re.compile(r'\.L[A-Za-z_]+\d+(?:_\d+)?\b')          # .LBB3_7 .Ltmp41 .LJTI3_0 .LCPI3_0 .Lfunc_end3 .Lexception2 .Lttbase0
STR_REF = re.compile(r'\.L\.str(?:\.\d+)?\b')
TABLE_REF = re.compile(r'\.L(?:JTI|CPI)\d+_\d+\b|\.Lexception\d+\b')
SECTION = re.compile(r'^\t\.(?:section|text|data|bss)\b')
LABEL = re.compile(r'^([.\w$@]+):')
TYPE = re.compile(r'^\t\.type\t([^,\s]+),@(function|object)')
SIZE = re.compile(r'^\t\.size\t([^,\s]+),')
COMM = re.compile(r'^\t\.l?comm\t([^,\s]+),(.*)$')
INTERNAL = re.compile(r'\b_ZL(\d+)(\w+)')


def unlocal(text):
    """_ZL5scaled -> _Z5scaled (a function keeps its mangling), _ZL9g_counter -> g_counter (a variable
    with external linkage is not mangled at all)."""
    def repl(m):
        n, rest = int(m.group(1)), m.group(2)
        if len(rest) < n:
            return m.group(0)
        return rest if len(rest) == n else '_Z%d%s' % (n, rest)
    return INTERNAL.sub(repl, text)


def own_source(path):
    p = path.replace('\\', '/')
    if not p.endswith('.cpp'):
        return False
    if '/third_party/' in p or p.startswith('src/vikings.exe') or p == 'src/_data.cpp' or p.startswith('src/runtime/'):
        return False
    return p.startswith('src/')


def compile_lines(make_vars):
    dry = subprocess.run(['make', '-B', '-n', '-k'] + make_vars, cwd=ROOT, capture_output=True, text=True)
    out = []
    for line in dry.stdout.splitlines():
        try:
            argv = shlex.split(line)
        except ValueError:
            continue
        if '-c' in argv and '-o' in argv and own_source(argv[-1]):
            out.append(argv)
    if not out:
        sys.exit('fnasm: make printed no compile lines:\n' + dry.stderr[-2000:])
    return out


def asm_argv(argv, opt):
    keep = []
    skip = False
    for a in argv[:-1]:
        if skip:
            skip = False
            continue
        if a == '-o':
            skip = True
            continue
        if a in ('-c', '-MMD', '-MP', '-Werror') or a.startswith(('-g', '-O', '-fsanitize', '-fno-sanitize', '-W')):
            continue
        keep.append(a)
    return keep + ['-S', opt, '-g0', '-fno-exceptions', '-fno-pic', '-fno-verbose-asm', '-w', '-o', '-', argv[-1]]


def block_after(lines, i, stop_at_label):
    """The directive lines that follow the label at line i: up to the next section switch, .size or
    .type — and, for a table that holds no labels of its own, up to the next label."""
    out = []
    for line in lines[i + 1:]:
        if SECTION.match(line) or SIZE.match(line) or TYPE.match(line):
            break
        if stop_at_label and LABEL.match(line):
            break
        if line.strip():
            out.append(line)
    return out


def normalise(asm):
    lines = asm.split('\n')
    kinds, label_at, comm = {}, {}, {}
    for i, line in enumerate(lines):
        m = TYPE.match(line)
        if m:
            kinds[m.group(1)] = m.group(2)
            continue
        m = LABEL.match(line)
        if m:
            label_at.setdefault(m.group(1), i)
            continue
        m = COMM.match(line)
        if m:
            comm[m.group(1)] = m.group(2)

    def literal(label):
        return '<' + ' '.join(s.strip() for s in block_after(lines, label_at[label], True)) + '>' if label in label_at else label

    def bundle(body):
        text, seen, queue = [], set(), list(body)
        k = 0
        while k < len(queue):
            line = queue[k]
            k += 1
            for ref in TABLE_REF.findall(line):
                if ref not in seen and ref in label_at:
                    seen.add(ref)
                    queue.append(ref + ':')
                    queue.extend(block_after(lines, label_at[ref], not ref.startswith('.Lexception')))
            text.append(STR_REF.sub(lambda m: literal(m.group(0)), line))
        names = {}
        joined = '\n'.join(text)
        joined = NUMBERED.sub(lambda m: names.setdefault(m.group(0), '.L%d' % len(names)), joined)
        return unlocal(joined).replace('@PLT', '')

    out = {}
    for sym, kind in kinds.items():
        if sym.startswith('.L.str'):
            continue                    # a literal is part of whoever refers to it
        name = unlocal(sym)
        if sym in label_at:
            start = label_at[sym]
            body = []
            for line in lines[start + 1:]:
                m = SIZE.match(line)
                if (m and m.group(1) == sym) or TYPE.match(line):
                    break
                if kind == 'object' and SECTION.match(line):
                    break
                if line.strip():
                    body.append(line)
            out[name] = bundle(body)
        elif sym in comm:
            out[name] = '\t.comm ' + comm[sym]
    return out


def snap(path, make_vars, opt, with_gen):
    jobs = [a for a in compile_lines(make_vars) if with_gen or '/gen/' not in a[-1]]

    def one(argv):
        r = subprocess.run(asm_argv(argv, opt), cwd=ROOT, capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit('fnasm: %s does not compile:\n%s' % (argv[-1], r.stderr[-3000:]))
        return argv[-1], normalise(r.stdout)

    units = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=int(os.environ.get('FNASM_JOBS', '6'))) as pool:
        for src, syms in pool.map(one, jobs):
            units[src] = syms
    with gzip.open(path, 'wt', encoding='utf-8') as f:
        json.dump({'opt': opt, 'vars': make_vars, 'units': units}, f)
    print('%s: %d sources, %d symbols' % (path, len(units), sum(len(u) for u in units.values())))


def by_name(snapshot):
    """name -> {digest: (text, unit)}: an inline function has a copy in every unit that uses it."""
    table = {}
    for unit, syms in snapshot['units'].items():
        for name, text in syms.items():
            table.setdefault(name, {})[hashlib.sha1(text.encode()).hexdigest()] = (text, unit)
    return table


def diff(a_path, b_path, show):
    with gzip.open(a_path, 'rt', encoding='utf-8') as f:
        a = by_name(json.load(f))
    with gzip.open(b_path, 'rt', encoding='utf-8') as f:
        b = by_name(json.load(f))
    gone = sorted(n for n in a if n not in b)
    new = sorted(n for n in b if n not in a)
    changed = sorted(n for n in a if n in b and set(a[n]) != set(b[n]))
    print('symbols: %d before, %d after; %d only before, %d only after, %d changed' % (len(a), len(b), len(gone), len(new), len(changed)))
    for title, names in (('only before', gone), ('only after', new), ('changed', changed)):
        for n in names[:40]:
            where = sorted({u for _, u in (a.get(n) or b[n]).values()})
            print('  %-11s %s  [%s]' % (title, n, ', '.join(where)))
        if len(names) > 40:
            print('  %-11s ... and %d more' % (title, len(names) - 40))
    if show:
        import difflib
        ta = '\n'.join(t for t, _ in a.get(show, {}).values()).split('\n')
        tb = '\n'.join(t for t, _ in b.get(show, {}).values()).split('\n')
        print('\n'.join(difflib.unified_diff(ta, tb, 'before', 'after', lineterm='', n=2)))
    return 1 if gone or new or changed else 0


def main():
    args = sys.argv[1:]
    if len(args) >= 2 and args[0] == 'snap':
        opt = next((a[len('--opt='):] for a in args if a.startswith('--opt=')), '-O0')
        make_vars = [a for a in args[2:] if not a.startswith('--')]
        snap(args[1], make_vars, opt, '--gen' in args)
        return 0
    if len(args) >= 3 and args[0] == 'diff':
        show = args[args.index('--show') + 1] if '--show' in args else None
        return diff(args[1], args[2], show)
    sys.exit(__doc__)


if __name__ == '__main__':
    sys.exit(main())
