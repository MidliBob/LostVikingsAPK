#!/usr/bin/env python3
"""The script VM's opcode handlers carry the words of the decompiler's table.

tools/data/lvsd.py names every opcode of the script VM once: OP_IDENT, one identifier per opcode beside the statement
the decompiler prints for it. The engine's handler of an opcode is v2_vm_op_<XX>_<word> — the opcode's number in two
upper-case hex digits and that word. This check keeps the two together:

  1. OP_IDENT has a word for every opcode from 00 to D7 and for nothing else; a word is an identifier, and it does
     not end in four or five hex digits — the tree reads such an ending of a function's name as the address of
     the original function it replicates (tests/call_order_audit.py pairs by it);
  2. the engine's table (v2_vm_optable in src/sdl/engine/vm_ops.cpp) gives every one of these opcodes a handler;
  3. the handler's name is v2_vm_op_<YY>_<word> with the opcode's own word; <YY> is the opcode itself or, when one
     handler serves several opcodes of the same word, the first of them;
  4. every handler the engine defines stands in the table (v2_vm_op_unimpl, the table's filler, aside);
  5. the generated executors (src/sdl/gen/*.gen.inc) call no handler the table does not have.

    python3 tests/opcode_names_check.py        # prints the violations, exit status 1 if there are any

No compiler and no game data are needed: the sources are scanned as text.
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TABLE = 'src/sdl/engine/vm_ops.cpp'
FILLER = 'v2_vm_op_unimpl'
FIRST, LAST = 0x00, 0xD7

ASSIGN = re.compile(r'v2_vm_optable\[0x([0-9A-Fa-f]{2})\]\s*=\s*(\w+)\s*;')
DEFINE = re.compile(r'^(?:static\s+)?void\s+(v2_vm_op_\w+)\s*\(\s*V2VM\s*&', re.M)
NAME = re.compile(r'v2_vm_op_([0-9A-F]{2})_([a-z][a-z0-9_]*)')
CALLED = re.compile(r'\b(v2_vm_op_\w+)\b')


def table_of(src):
    """opcode -> the handlers the table assigns to it (a correct table assigns one)."""
    out = {}
    for m in ASSIGN.finditer(src):
        out.setdefault(int(m.group(1), 16), set()).add(m.group(2))
    return out


def check(ident, table_src, engine_srcs, gen_srcs):
    """The violations, as texts. ident: opcode -> word; the sources are texts (engine_srcs, gen_srcs: name -> text)."""
    errors = []
    # 1
    want = set(range(FIRST, LAST + 1))
    for op in sorted(want - set(ident)):
        errors.append('OP_IDENT: opcode %02X has no word' % op)
    for op in sorted(set(ident) - want):
        errors.append('OP_IDENT: %02X is not an opcode of the VM (00..%02X)' % (op, LAST))
    for op, word in sorted(ident.items()):
        if not isinstance(word, str) or not re.fullmatch(r'[a-z][a-z0-9_]*', word):
            errors.append('OP_IDENT: the word of opcode %02X is not an identifier: %r' % (op, word))
        elif re.search(r'(?:^|_)[0-9a-f]{4,5}$', word):
            errors.append('OP_IDENT: the word of opcode %02X ends like an address: %s' % (op, word))
    # 2, 3
    table = table_of(table_src)
    handlers = set()
    for op in sorted(want):
        got = table.get(op, set()) - {FILLER}
        if not got:
            errors.append('%s: opcode %02X has no handler in v2_vm_optable' % (TABLE, op))
            continue
        if len(got) > 1:
            errors.append('%s: opcode %02X is given %d handlers: %s' % (TABLE, op, len(got), ', '.join(sorted(got))))
        for h in sorted(got):
            handlers.add(h)
            m = NAME.fullmatch(h)
            word = ident.get(op)
            if not m:
                errors.append('%s: the handler of opcode %02X, %s, is not v2_vm_op_<XX>_<word>' % (TABLE, op, h))
                continue
            own = int(m.group(1), 16)
            if word is not None and m.group(2) != word:
                errors.append('%s: opcode %02X is `%s` in OP_IDENT, its handler is %s' % (TABLE, op, word, h))
            if own != op and (own > op or ident.get(own) != word):
                errors.append('%s: opcode %02X is served by %s, the handler of another opcode with another word'
                              % (TABLE, op, h))
    for op in sorted(set(table) - want):
        if table[op] - {FILLER}:
            errors.append('%s: v2_vm_optable[0x%02X] is set, and %02X is not an opcode of the VM' % (TABLE, op, op))
    # 4
    for name, src in sorted(engine_srcs.items()):
        for m in DEFINE.finditer(src):
            h = m.group(1)
            if h != FILLER and h not in handlers:
                errors.append('%s: %s is defined and v2_vm_optable does not have it' % (name, h))
    # 5
    for name, src in sorted(gen_srcs.items()):
        for h in sorted(set(CALLED.findall(src)) - handlers - {FILLER}):
            errors.append('%s: calls %s, which v2_vm_optable does not have' % (name, h))
    return errors, len(handlers)


def read(path):
    with open(os.path.join(ROOT, path), 'rb') as fh:
        return fh.read().decode('latin-1')


def main():
    sys.path.insert(0, os.path.join(ROOT, 'tools', 'data'))
    import lvsd
    engine = {os.path.relpath(f, ROOT): read(os.path.relpath(f, ROOT))
              for f in sorted(glob.glob(os.path.join(ROOT, 'src/sdl/engine/*.cpp')))}
    gen = {os.path.relpath(f, ROOT): read(os.path.relpath(f, ROOT))
           for f in sorted(glob.glob(os.path.join(ROOT, 'src/sdl/gen/*.gen.inc')))
           if not f.endswith('v2_vm_gen_decls.gen.inc')}
    errors, n_handlers = check(lvsd.OP_IDENT, engine[TABLE], engine, gen)
    for e in errors:
        print(e)
    if errors:
        print('%d violation(s)' % len(errors))
        return 1
    print('opcode_names_check: %d opcodes, %d handlers, 0 violations' % (LAST - FIRST + 1, n_handlers))
    return 0


if __name__ == '__main__':
    sys.exit(main())
