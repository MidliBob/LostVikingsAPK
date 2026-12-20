#!/usr/bin/env python3
"""The environment variables the sources read and the table that documents them agree.

Every read of the environment in the port's own sources goes through debug/vars.h (dbg::is_set("V2_X") and its
kin), and debug/vars.cpp holds one row per variable: its name, the form of its value, the builds that read it, what
it does — the table `--debug-vars` prints. This check keeps the two together:

  1. no source of the port calls getenv on its own (the original's translation, src/vikings.exe_seg000.cpp, keeps
     its direct calls: its hooks are read here as they stand);
  2. every read names its variable by a string literal, and the name has a row;
  3. every row is read somewhere;
  4. a row's builds are the builds that compile a read of the variable: the game or the test build, windowed or
     headless — taken from the Makefile's source lists and from the #if conditions on V2_ONLY and HEADLESS around
     each read (a condition on anything else counts as true both ways);
  5. a row's form agrees with how the variable is read: no form (any value turns it on) when every read is
     is_set, `1` when every read is is_one, `0` when every read is is_zero, and some form otherwise;
  6. the rows stand in alphabetical order, each name once, each with a description.

    python3 tests/debug_vars_check.py        # prints the violations, exit status 1 if there are any

No compiler and no game data are needed: the sources are scanned as text.
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

TABLE = 'src/sdl/debug/vars.cpp'
HEADER = 'src/sdl/debug/vars.h'
ACCESSORS = ('var', 'is_set', 'is_one', 'is_zero', 'has_value', 'num_if_set', 'num_if_value')
# the original's translation reads the environment directly: its hooks are not the port's code
RAW_ALLOWED = ('src/vikings.exe_seg000.cpp',)
# where the scan looks; gen/ is generated code and third_party/ others' — neither reads the environment
SCAN_DIRS = ('src', 'src/runtime', 'src/sdl', 'src/sdl/app', 'src/sdl/debug', 'src/sdl/engine', 'src/sdl/engine/fntest',
             'src/sdl/headless', 'src/sdl/net', 'src/sdl/verify')
INCLUDE_DIRS = ('src/sdl', 'src/runtime', 'src/rendering')          # the Makefile's -I list

# a build is one bit: the game or the test build (orig + mirror), each windowed or headless
GW, GH, TW, TH = 1, 2, 4, 8
# the names vars.cpp writes them by: lower-case, for HEADLESS is a macro of the headless builds
MASKS = {'gw': GW, 'gh': GH, 'tw': TW, 'th': TH,
         'all': GW | GH | TW | TH, 'game': GW | GH, 'test': TW | TH, 'headless': GH | TH, 'windowed': GW | TW}
CONFIGS = ((GW, {'TEST': False, 'HEADLESS': False}), (GH, {'TEST': False, 'HEADLESS': True}),
           (TW, {'TEST': True, 'HEADLESS': False}), (TH, {'TEST': True, 'HEADLESS': True}))


def macros(config):
    """What the Makefile defines for a configuration, as far as the conditions around a read go."""
    return {'V2_ONLY': not config['TEST'], 'HEADLESS': config['HEADLESS']}


def mask_name(mask):
    for name in ('all', 'game', 'test', 'headless', 'windowed', 'gw', 'gh', 'tw', 'th'):
        if MASKS[name] == mask:
            return name
    return ' | '.join(n for n in ('gw', 'gh', 'tw', 'th') if mask & MASKS[n]) or '0'


def read(path):
    with open(os.path.join(ROOT, path), 'rb') as f:
        return f.read().decode('latin-1')           # the original's side carries raw bytes in its strings


def scanned_files():
    out = []
    for d in SCAN_DIRS:
        full = os.path.join(ROOT, d)
        if os.path.isdir(full):
            out += sorted(d + '/' + f for f in os.listdir(full) if f.endswith(('.cpp', '.h', '.inc')))
    return out


def without_comments(src):
    """The text with its comments blanked; string and character literals stay, offsets and lines unchanged."""
    out = list(src)
    i, n = 0, len(src)
    while i < n:
        c = src[i]
        if src.startswith('//', i):
            j = src.find('\n', i)
            j = n if j < 0 else j
            for k in range(i, j):
                out[k] = ' '
            i = j
        elif src.startswith('/*', i):
            j = src.find('*/', i + 2)
            j = n - 2 if j < 0 else j
            for k in range(i, j + 2):
                if out[k] != '\n':
                    out[k] = ' '
            i = j + 2
        elif c == '"' or c == "'":
            if c == "'" and i > 0 and (src[i - 1].isalnum() or src[i - 1] == '_'):
                i += 1                                   # a digit separator (1'000) or a suffix, not a literal
                continue
            j = i + 1
            while j < n and src[j] != c and src[j] != '\n':
                j += 2 if src[j] == '\\' else 1
            i = j + 1
        else:
            i += 1
    return ''.join(out)


# ---------------------------------------------------------------------------------------------------------------------
# The Makefile: which sources a configuration compiles
# ---------------------------------------------------------------------------------------------------------------------
def makefile_sources(mk):
    """{build bit: set of the .cpp files of CXX_SRCS} for the four configurations. The lists hang on TEST and
    HEADLESS alone; a condition on anything else around them is an error (this check would not know the answer)."""
    logical, cur = [], ''
    for raw in mk.split('\n'):
        if raw.endswith('\\'):
            cur += raw[:-1] + ' '
            continue
        logical.append(cur + raw)
        cur = ''
    assigns, stack = [], []                 # a condition: (variable, must it be defined) — variable None: not ifdef / ifndef
    for line in logical:
        s = line.strip()
        m = re.match(r'(ifdef|ifndef)\s+(\w+)\s*$', s)
        if m:
            stack.append((m.group(2), m.group(1) == 'ifdef'))
        elif re.match(r'(ifeq|ifneq)\b', s):
            stack.append((None, None))
        elif re.match(r'else\b', s):
            if s != 'else':
                raise ValueError('Makefile: `%s` — an else with a condition is not read by this check' % s)
            var, want = stack[-1]
            stack[-1] = (var, None if want is None else not want)
        elif s == 'endif':
            stack.pop()
        elif not line.startswith('\t'):
            m = re.match(r'([A-Za-z_]\w*)\s*(:=|\+=|\?=|=)\s*(.*)$', line)
            if m:
                assigns.append((tuple(stack), m.group(1), m.group(2), m.group(3)))
    relevant, grew = {'CXX_SRCS'}, True
    while grew:
        grew = False
        for _, var, _, value in assigns:
            if var in relevant:
                for ref in re.findall(r'\$\((\w+)\)', value):
                    if ref not in relevant:
                        relevant.add(ref)
                        grew = True
    out = {}
    for bit, config in CONFIGS:
        values = {}
        for conds, var, op, value in assigns:
            if var not in relevant:
                continue
            holds = True
            for cvar, want in conds:
                if cvar not in config:
                    raise ValueError('Makefile: %s is assigned under a condition on %s — the source lists are '
                                     'expected to hang on TEST and HEADLESS alone' % (var, cvar or 'ifeq / ifneq'))
                if config[cvar] != want:
                    holds = False
            if not holds:
                continue
            expanded = re.sub(r'\$\((\w+)\)', lambda r: values.get(r.group(1), ''), value)
            if op == '+=':
                values[var] = (values.get(var, '') + ' ' + expanded).strip()
            elif op == '?=':
                values.setdefault(var, expanded)
            else:
                values[var] = expanded
        out[bit] = set(w for w in values.get('CXX_SRCS', '').split() if w.endswith('.cpp'))
    return out


# ---------------------------------------------------------------------------------------------------------------------
# The preprocessor's conditions: in which configurations a line may be compiled
# ---------------------------------------------------------------------------------------------------------------------
def not3(a):
    return None if a is None else not a


def and3(a, b):
    if a is False or b is False:
        return False
    return None if a is None or b is None else True


def or3(a, b):
    if a is True or b is True:
        return True
    return None if a is None or b is None else False


def cond3(expr, known):
    """A #if expression under the known macros: True, False, or None when it hangs on anything else."""
    tokens = re.findall(r'defined|[A-Za-z_]\w*|\d+|&&|\|\||[!()]|\S', expr)
    pos = [0]

    def peek():
        return tokens[pos[0]] if pos[0] < len(tokens) else None

    def take():
        pos[0] += 1
        return tokens[pos[0] - 1]

    class Unknown(Exception):
        pass

    def unary():
        t = peek()
        if t == '!':
            take()
            return not3(unary())
        if t == '(':
            take()
            v = disj()
            if peek() != ')':
                raise Unknown()
            take()
            return v
        if t == 'defined':
            take()
            paren = peek() == '('
            if paren:
                take()
            name = take() if peek() is not None else None
            if name is None or not re.match(r'[A-Za-z_]\w*$', name):
                raise Unknown()
            if paren:
                if peek() != ')':
                    raise Unknown()
                take()
            return known.get(name)
        if t is not None and re.match(r'\d+$', t):
            take()
            return int(t) != 0
        if t is not None and re.match(r'[A-Za-z_]\w*$', t):
            take()
            if peek() == '(':
                raise Unknown()                            # a function-like macro
            return known.get(t)                            # -DNAME defines it as 1; an unknown name stays unknown
        raise Unknown()

    def conj():
        v = unary()
        while peek() == '&&':
            take()
            v = and3(v, unary())
        return v

    def disj():
        v = conj()
        while peek() == '||':
            take()
            v = or3(v, conj())
        return v

    try:
        v = disj()
        if peek() is not None:
            return None
        return v
    except (Unknown, IndexError):
        return None


def line_masks(text):
    """[mask] per line (index 0 = line 1): the builds in which the line may be compiled, by the #if conditions
    around it. `text` has its comments blanked."""
    lines = text.split('\n')
    out = []
    stack = []                                # per open #if: {bit: [current branch, some branch taken so far]}
    for line in lines:
        m = re.match(r'\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)$', line)
        if m:
            d, arg = m.group(1), m.group(2).strip()
            if d in ('if', 'ifdef', 'ifndef'):
                level = {}
                for bit, config in CONFIGS:
                    known = macros(config)
                    if d == 'ifdef':
                        v = known.get(arg.split()[0]) if arg else None
                    elif d == 'ifndef':
                        v = not3(known.get(arg.split()[0]) if arg else None)
                    else:
                        v = cond3(arg, known)
                    level[bit] = [v, v]
                stack.append(level)
            elif d == 'elif' and stack:
                for bit, config in CONFIGS:
                    cur, taken = stack[-1][bit]
                    v = cond3(arg, macros(config))
                    stack[-1][bit] = [and3(not3(taken), v), or3(taken, v)]
            elif d == 'else' and stack:
                for bit, _ in CONFIGS:
                    cur, taken = stack[-1][bit]
                    stack[-1][bit] = [not3(taken), True]
            elif d == 'endif' and stack:
                stack.pop()
        mask = 0
        for bit, _ in CONFIGS:
            if all(level[bit][0] is not False for level in stack):
                mask |= bit
        out.append(mask)
    return out


def includes(text):
    """[(line, path)] of the quoted #include lines; `text` has its comments blanked."""
    out = []
    for i, line in enumerate(text.split('\n')):
        m = re.match(r'\s*#\s*include\s*"([^"]+)"', line)
        if m:
            out.append((i + 1, m.group(1)))
    return out


def resolve(includer, path, known_files):
    for base in (os.path.dirname(includer),) + INCLUDE_DIRS:
        cand = os.path.normpath(os.path.join(base, path)).replace(os.sep, '/')
        if cand in known_files:
            return cand
    return None


def file_masks(by_config, texts):
    """{file: mask}: a source file is compiled where the Makefile lists it; a header or an .inc where something
    that includes it is — on the include line's own conditions."""
    masks = {f: 0 for f in texts}
    for bit, files in by_config.items():
        for f in files:
            if f in masks:
                masks[f] |= bit
    edges = []
    for f, text in texts.items():
        lm = line_masks(text)
        for line, path in includes(text):
            target = resolve(f, path, texts)
            if target is not None and not target.endswith('.cpp'):
                edges.append((f, target, lm[line - 1]))
    changed = True
    while changed:
        changed = False
        for f, target, guard in edges:
            add = masks[f] & guard & ~masks[target]
            if add:
                masks[target] |= add
                changed = True
    return masks


# ---------------------------------------------------------------------------------------------------------------------
# The reads and the table
# ---------------------------------------------------------------------------------------------------------------------
READ = re.compile(r'\bdbg\s*::\s*(%s)\s*\(\s*(?:"([^"\n]*)")?' % '|'.join(ACCESSORS))
RAW = re.compile(r'(?<![\w.>])(?:std\s*::\s*)?(?:secure_getenv|SDL_getenv|getenv)\s*\(\s*(?:"([^"\n]*)")?')


def reads(path, text):
    """[(line, how, name)] — how: an accessor of debug/vars.h, or `getenv` for a direct call; name None when the
    call does not name its variable by a literal. `text` has its comments blanked."""
    out = []
    for i, line in enumerate(text.split('\n')):
        for m in READ.finditer(line):
            out.append((i + 1, m.group(1), m.group(2)))
        for m in RAW.finditer(line):
            how = 'getenv'
            if m.group(1) is not None:
                # a direct call taken as a truth is a read of `the variable is set`
                before, after = line[:m.start()], line[m.end():]
                closed = re.match(r'\s*\)\s*(\?\s*1\s*:\s*0|&&|\|\||\))', after)
                if closed and (closed.group(1) != ')' or re.search(r'\bif\s*\(\s*$', before)):
                    how = 'getenv:is_set'
            out.append((i + 1, how, m.group(1)))
    return out


ROW = re.compile(r'\{\s*"([^"\n]*)"\s*,\s*"([^"\n]*)"\s*,\s*([a-z_|\s]+?)\s*,\s*((?:"(?:[^"\\\n]|\\.)*"\s*)+)\}')


def table_rows(text):
    """[(name, form, mask or None, description, line)] of the table. `text` has its comments blanked."""
    out = []
    for m in ROW.finditer(text):
        expr = m.group(3)
        mask = 0
        for part in expr.split('|'):
            part = part.strip()
            if part not in MASKS:
                mask = None
                break
            mask |= MASKS[part]
        desc = ''.join(re.findall(r'"((?:[^"\\\n]|\\.)*)"', m.group(4)))
        out.append((m.group(1), m.group(2), mask, desc, text.count('\n', 0, m.start()) + 1))
    return out


def table_constants(text):
    """{name: value} of the build constants vars.cpp declares (gw = 1, all = gw | gh | ...)."""
    out = {}
    for m in re.finditer(r'\b(gw|gh|tw|th|all|game|test|headless|windowed)\s*=\s*([a-z0-9_|\s]+?)\s*[,}]', text):
        value = 0
        for part in m.group(2).split('|'):
            part = part.strip()
            value |= int(part) if part.isdigit() else out.get(part, 0)
        out[m.group(1)] = value
    return out


def check(files=None, makefile=None):
    """The list of violations, each a line of text."""
    if files is None:
        files = {f: read(f) for f in scanned_files()}
    if makefile is None:
        makefile = read('Makefile')
    errors = []
    texts = {f: without_comments(t) for f, t in files.items()}
    try:
        by_config = makefile_sources(makefile)
    except ValueError as e:
        return [str(e)]
    masks = file_masks(by_config, texts)

    seen = {}                                   # name -> [(file, line, how, mask)]
    for f in sorted(texts):
        found = reads(f, texts[f])
        if not found:
            continue
        lm = line_masks(texts[f])
        for line, how, name in found:
            if how.startswith('getenv'):
                if f == HEADER:
                    continue                    # the one call every read goes through
                if f not in RAW_ALLOWED:
                    errors.append('%s:%d: getenv is called directly — read the variable through debug/vars.h '
                                  '(dbg::is_set and its kin)' % (f, line))
                    continue
            if name is None:
                errors.append('%s:%d: the variable is not named by a string literal — the table cannot be '
                              'checked against this read' % (f, line))
                continue
            mask = masks.get(f, 0) & lm[line - 1]
            if masks.get(f, 0) == 0:
                errors.append('%s:%d: %s is read in a file no build of the Makefile compiles' % (f, line, name))
            seen.setdefault(name, []).append((f, line, how.split(':')[-1], mask))

    if TABLE not in texts:
        return errors + ['%s: the table is missing' % TABLE]
    rows = table_rows(texts[TABLE])
    consts = table_constants(texts[TABLE])
    for name, value in sorted(MASKS.items()):
        if consts.get(name) != value:
            errors.append('%s: the build constant %s is %s there and %d in this check' % (TABLE, name, consts.get(name), value))
    names = [r[0] for r in rows]
    for a, b in zip(names, names[1:]):
        if a == b:
            errors.append('%s: %s has two rows' % (TABLE, a))
        elif a > b:
            errors.append('%s: the rows are not in alphabetical order (%s before %s)' % (TABLE, a, b))
    by_name = {r[0]: r for r in rows}
    for name in sorted(seen):
        if name not in by_name:
            f, line, _, _ = seen[name][0]
            errors.append('%s:%d: %s has no row in %s' % (f, line, name, TABLE))
    for name, form, mask, desc, line in rows:
        where = '%s:%d: %s' % (TABLE, line, name)
        if name not in seen:
            errors.append('%s is read nowhere' % where)
            continue
        if not desc.strip():
            errors.append('%s has no description' % where)
        want = 0
        for _, _, _, m in seen[name]:
            want |= m
        if mask is None:
            errors.append('%s: its builds are not written with the build constants' % where)
        elif mask != want:
            errors.append('%s: its builds are %s, and the builds that read it are %s' % (where, mask_name(mask), mask_name(want)))
        hows = set(how for _, _, how, _ in seen[name])
        fixed = {'is_set': '', 'is_one': '1', 'is_zero': '0'}.get(next(iter(hows))) if len(hows) == 1 else None
        if fixed is not None:
            if form != fixed:
                errors.append('%s: every read is %s, so its form is "%s", not "%s"' % (where, next(iter(hows)), fixed, form))
        elif form == '':
            errors.append('%s: it is not read by is_set alone, so it needs a form' % where)
    return errors


def main():
    errors = check()
    for e in errors:
        print(e)
    if errors:
        print('%d violation(s)' % len(errors))
        return 1
    files = {f: without_comments(read(f)) for f in scanned_files()}
    n_reads = sum(len(reads(f, t)) for f, t in files.items()) - 1          # less the call inside dbg::var
    print('debug_vars_check: %d variables, %d reads, 0 violations' % (len(table_rows(files[TABLE])), n_reads))
    return 0


if __name__ == '__main__':
    sys.exit(main())
