#!/usr/bin/env python3
"""What a module gives the others is declared once, in its header.

A source file that declares another file's function or variable for itself (`extern int x;`, a prototype at the
top of the file or inside a function) keeps a private copy of that declaration: nothing compares it with the
definition, and a copy that drifts — another type, another linkage — links and misbehaves (presenter.cpp read
v2_vga_crtc, a uint32_t, through `extern uint16_t`; the C scaffolding of src/rendering carried the draw-info
struct with another layout). This check keeps the copies out:

  1. no source file — the port's own (src/sdl) or the original's side (src/runtime, src/vikings.exe*.cpp) —
     declares a name that a header of src/sdl declares;
  2. in the port's own sources every `extern` declaration and every prototype names something the same file
     defines (a forward declaration), or a library / third-party symbol of the short list below — a file a
     source includes by a name ending in .inc (engine/fntest/<file>.inc, the function tests' wrappers) is a
     part of that source: held to the same rules, with the source's definitions for its own;
  3. no name is declared by two headers.

    python3 tests/declarations_check.py        # prints the violations, exit status 1 if there are any

No compiler and no game data are needed: the sources are scanned as text (comments and string literals blanked).
"""
import functools
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# library and third-party symbols a source file may declare for itself: they have no header of ours
ALLOWED = {
    '__gcov_dump',                                              # libgcov
    'hqxInit', 'hq2x_32', 'hq3x_32', 'hq4x_32',                 # third_party/hqx (C)
}
ALLOWED_PREFIXES = ('nsc55_',)                                  # third_party/nuked_sc55's embedding surface


def listing(sub, suffix):
    d = os.path.join(ROOT, sub)
    return sorted(os.path.join(sub, f) for f in os.listdir(d) if f.endswith(suffix))


# the port's own code: src/sdl and its directories (gen/ holds the generated executors, third_party/ others' code)
OWN_DIRS = ('src/sdl', 'src/sdl/engine', 'src/sdl/app', 'src/sdl/net', 'src/sdl/verify', 'src/sdl/debug', 'src/sdl/headless')


def own_sources():
    return [p for d in OWN_DIRS for p in listing(d, '.cpp')]


def orig_sources():
    return listing('src/runtime', '.cpp') + [p for p in listing('src', '.cpp')]


def headers():
    return [p for d in OWN_DIRS for p in listing(d, '.h')]


def read(path):
    with open(os.path.join(ROOT, path), 'rb') as f:
        return f.read().decode('latin-1')           # the original's side carries raw bytes in its strings


# a source's own textual part: `#include "engine/fntest/camera.inc"` (gen/*.gen.inc is the generated executors' code)
PART = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"((?!gen/)[^"\n]+\.inc)"', re.M)


def parts(src):
    """[(path, text)] of the files a source includes by a name ending in .inc: text compiled as that source's own
    (engine/fntest/<file>.inc — the function tests' wrappers of an engine file, the end of its translation unit in
    test mode). They are held to the same rules, and what the source defines is theirs to forward-declare."""
    out = []
    for m in PART.finditer(src):
        path = 'src/sdl/' + m.group(1)
        try:
            out.append((path, read(path)))
        except (OSError, KeyError):
            pass
    return out


@functools.lru_cache(maxsize=8)
def code_view(src):
    """The text with comments and the contents of string / character literals blanked; offsets unchanged."""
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
            for k in range(i + 1, min(j, n)):
                out[k] = ' '
            i = j + 1
        else:
            i += 1
    return ''.join(out)


def statement_end(cv, j):
    """The offset of the `;` or `{` that ends the declarator starting at j (parentheses skipped)."""
    depth = 0
    while j < len(cv):
        ch = cv[j]
        if ch == '(':
            depth += 1
        elif ch == ')':
            depth -= 1
        elif depth == 0 and ch in ';{':
            return j
        j += 1
    return j


def declared_names(text):
    """The names a declaration introduces: `T f(args)` -> f; `T (*hook)(args)` -> hook; `T a, b[4]` -> a, b."""
    text = ' '.join(text.split())
    if '(' in text:
        m = re.match(r'[^(]*\(\s*\*\s*([A-Za-z_]\w*)\s*\)', text)        # a pointer to function
        if m:
            return [m.group(1)]
        ids = re.findall(r'[A-Za-z_]\w*', text.split('(')[0])
        return ids[-1:]
    names = []
    for part in re.sub(r'\[[^\]]*\]', '', text).split(','):
        ids = re.findall(r'[A-Za-z_]\w*', part.split('=')[0])
        if ids:
            names.append(ids[-1])
    return names


def extern_declarations(src):
    """[(line, name, text)] for every `extern` DECLARATION of the text, at any scope. A definition written with
    `extern "C"` (a body or an initialiser follows) and an `extern "C" { ... }` block are not declarations; the
    declarations inside such a block are found by the prototype scan."""
    cv = code_view(src)
    out = []
    for m in re.finditer(r'\bextern\b', cv):
        j = m.end()
        mm = re.match(r'\s*"\s*"\s*', cv[j:])              # the blanked "C" / "C++"
        if mm:
            j += mm.end()
        if cv[j:j + 1] == '{':
            continue
        k = statement_end(cv, j)
        if k >= len(cv) or cv[k] == '{':
            continue                                       # a function definition
        text = cv[j:k]
        if re.search(r'=', re.sub(r'\([^()]*\)', '', text)) and '(' not in text.split('=')[0]:
            continue                                       # `extern "C" int x = 0;` defines
        line = src.count('\n', 0, m.start()) + 1
        for name in declared_names(text):
            out.append((line, name, ' '.join(text.split())))
    return out


PROTOTYPE = re.compile(
    r'(?:(?<=[;{}\n])|\A)[ \t]*((?:[A-Za-z_][\w:]*(?:\s*<[^;{}()]*>)?[\s\*&]+)+?)([A-Za-z_]\w*)\s*\(((?:[^;{}()]|\([^()]*\))*)\)\s*(?:const\s*)?;')
NOT_TYPES = {'return', 'else', 'delete', 'new', 'throw', 'goto', 'case', 'typedef', 'using', 'co_return', 'do', 'sizeof'}


def brace_depth_map(cv):
    """depth[i] = how many `{` are open before offset i, not counting `extern "C" {` and `namespace {` blocks."""
    transparent = set()
    for m in re.finditer(r'\bextern\s*"\s*"\s*\{|\bnamespace\b[^;{}]*\{', cv):
        transparent.add(m.end() - 1)
    depth = [0] * (len(cv) + 1)
    stack = []
    d = 0
    for i, ch in enumerate(cv):
        depth[i] = d
        if ch == '{':
            stack.append(i in transparent)
            if not stack[-1]:
                d += 1
        elif ch == '}' and stack:
            if not stack.pop():
                d -= 1
    depth[len(cv)] = d
    return depth


def prototypes(src):
    """[(line, name, text)] for every function prototype without the word `extern`, at file or namespace scope
    (inside `extern "C" { }` and `namespace { }` too)."""
    cv = code_view(src)
    cv = re.sub(r'^[ \t]*#[^\n]*(?:\\\n[^\n]*)*', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), cv, flags=re.M)
    depth = brace_depth_map(cv)
    out = []
    for m in PROTOTYPE.finditer(cv):
        if depth[m.start(2)] != 0:
            continue
        head = m.group(1).split()
        if not head or head[0] in NOT_TYPES or 'extern' in head or 'friend' in head or 'operator' in m.group(1):
            continue
        if re.fullmatch(r'[A-Z0-9_]+', m.group(2)) and len(head) == 1 and head[0].isupper():
            continue                                       # a macro invocation
        out.append((src.count('\n', 0, m.start(2)) + 1, m.group(2), ' '.join(m.group(0).strip(';{} \n\t').split()) + ';'))
    return out


def defines(src, name):
    """Does the text define `name` — a function with a body, or a variable?"""
    cv = code_view(src)
    for m in re.finditer(r'(?<![\w.>:])' + re.escape(name) + r'\s*\(', cv):
        i, depth = m.end() - 1, 0
        while i < len(cv):
            if cv[i] == '(':
                depth += 1
            elif cv[i] == ')':
                depth -= 1
                if depth == 0:
                    break
            i += 1
        tail = re.match(r'\s*(?:const\b\s*)?(?:noexcept\b\s*)?', cv[i + 1:])
        j = i + 1 + tail.end()
        if cv[j:j + 1] == '{':
            before = cv[cv.rfind('\n', 0, m.start()) + 1:m.start()]
            if re.search(r'[\w\*&>\]]\s*$', before):       # a type precedes the name: a definition, not a call
                return True
    var = re.compile(r'^[ \t]*(?:extern\s*"\s*"\s*\{\s*)?(?!extern\b|return\b|typedef\b)(?:[A-Za-z_][\w:]*(?:<[^;{}()\n]*>)?[\s\*&]+)+(?:[A-Za-z_]\w*\s*(?:\[[^\]]*\]\s*)*(?:=[^,;]*|\{[^};]*\})?\s*,\s*)*'
                     + re.escape(name) + r'\s*(?:\[[^\]]*\]\s*)*(?:=|\{|;|,)', re.M)
    return bool(var.search(cv))


def allowed(name):
    return name in ALLOWED or name.startswith(ALLOWED_PREFIXES)


def header_names():
    """name -> the headers that declare it (extern declarations and prototypes at file scope)."""
    names = {}
    for h in headers():
        src = read(h)
        for _, name, _ in extern_declarations(src) + prototypes(src):
            names.setdefault(name, set()).add(h)
    return names


def check(own=None, orig=None, hdr_names=None):
    """The violations as (path, line, text) tuples."""
    own = own_sources() if own is None else own
    orig = orig_sources() if orig is None else orig
    hdr_names = header_names() if hdr_names is None else hdr_names
    bad = []

    def unit(path):
        """The texts of a source — the file, and for the port's own code its parts — and all of it as one text:
        what the translation unit defines."""
        src = read(path)
        texts = [(path, src)] + (parts(src) if path in own else [])
        return texts, '\n'.join(text for _, text in texts)

    for path in own + orig:
        texts, whole = unit(path)
        # (the header as an include names it: its path under src/sdl)
        where = lambda name: ', '.join(sorted(h[len('src/sdl/'):] if h.startswith('src/sdl/') else h for h in hdr_names[name]))
        for at, src in texts:
            for line, name, text in extern_declarations(src):
                if name in hdr_names:
                    bad.append((at, line, '`%s` is declared in %s: include it instead of `extern %s;`' % (name, where(name), text)))
            for line, name, text in prototypes(src):
                if name in hdr_names and not defines(whole, name):     # a forward declaration of the file's own function may stay
                    bad.append((at, line, '`%s` is declared in %s: include it instead of `%s`' % (name, where(name), text)))
    for path in own:
        texts, whole = unit(path)
        seen = set()
        for at, src in texts:
            for line, name, text in extern_declarations(src) + prototypes(src):
                if name in hdr_names or name in seen or allowed(name):
                    continue
                seen.add(name)
                if not defines(whole, name):
                    bad.append((at, line, '`%s` is declared here and defined elsewhere: its declaration belongs in the '
                                          'header of the file that defines it (%s)' % (name, text)))
    for name, hs in sorted(hdr_names.items()):
        if len(hs) > 1:
            bad.append((sorted(hs)[0], 0, '`%s` is declared by %d headers: %s' % (name, len(hs), ', '.join(sorted(hs)))))
    return bad


def main():
    bad = check()
    for path, line, text in bad:
        print('%s:%d: %s' % (path, line, text))
    print('declarations: %d source files (and %d parts included by name), %d headers, %d violations'
          % (len(own_sources()) + len(orig_sources()), sum(len(parts(read(p))) for p in own_sources()), len(headers()), len(bad)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
