#!/usr/bin/env python3
"""The engine's functions reach the game's state through GameState.

A function of the engine takes the state as `GameState& g` (src/sdl/v2_gamestate.h) and names what it reads and
stores — g.level(), g.obj_world_x(i), g.word(addr), ObjMem{g, slot}.u16(col) — so that the typed carrier follows
every store. This check keeps the files that have been moved to it so. They are MOVED below, by their place under
src/sdl: the engine's files with the script VM's, the debug probes and the watch points' listeners, the co-op, the
application's services, the sound bridge, the render passes and the presenter's compositor. (The function tests'
wrappers, engine/fntest/*.inc, take a case's image by design and build the state from it; test mode's
verification layer compares images and is not in the list.)

  1. No function of a moved file or of its header takes the DS as its first parameter by a pointer: `uint8_t* s`,
     `shadow` or `ds` (const or not, named or commented out). The one-line pointer overloads of rule 4 are the
     exception, and the functions listed in POINTER_TAKERS with their reasons.
  2. No view of the game's DS is built by hand: no v2gs() of a state's image, of the game's own DS, or of a
     parameter of rule 1's kind. (A view of another image — the original's DS in test mode — is no view of the
     game's.)
  3. The image is not read or stored by its address: no word helper (ld16u, st16, ...), no index, no memset /
     memcpy / memmove / fread and no pointer arithmetic on `g.ds`, `g_game.ds`, a VM's `vm.g.ds` or
     `v2_vm_shadow_ds`, and no local pointer is set to the image (`uint8_t* p = g.ds;`: what is read through it
     is read past this check). Handing the image itself to code that still takes a pointer — the sound driver,
     the carrier's own functions, test mode's compares — is what `g.ds` is for. The places that do address the
     image are listed in EXCEPTIONS with their reasons.
  4. A pointer overload of a moved function — `inline ... name(uint8_t* s, ...) { GameState g{s}; ... }` in a
     header of the port — has a caller that needs it: somewhere in the port's sources the function is called with a
     first argument that is not a state (g, w, g_game, scratch, replay, work, a VM's vm.g, a snapshot's
     cur.state, a pass's v2_render_state()), or is named without being called (a function pointer). An overload
     nobody needs any more is to be removed with its last caller.
  5. The generated executors (src/sdl/gen/*.gen.inc) name no image: no `vm.shadow`, no `vm.ds`, no v2gs(). Their
     generator (tools/data/gen_transpile.py) emits the accessors of the VM's state, `vm.g.field()`.
  6. The image is not copied or written out whole: no memcpy / memmove with the image as its source, no fwrite
     of it. A state as 64 KB of bytes is what step N4 takes out of the game build; the places that still take it
     so — the snapshot the presenter composes from, the debug dumps — are in EXCEPTIONS.

    python3 tests/state_access_check.py        # prints the violations, exit status 1 if there are any

No compiler and no game data are needed: the sources are scanned as text, comments and string literals aside.
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SDL = 'src/sdl/'
ENGINE = SDL + 'engine/'
MOVED = ['engine/camera', 'engine/hud', 'engine/input', 'engine/level', 'engine/loop', 'engine/objects',
         'engine/palette', 'engine/resources', 'engine/sound', 'engine/startup', 'engine/text', 'engine/video',
         'net/coop_engine', 'v2_coop', 'app/locale', 'app/lvx', 'app/parallax', 'app/state_image', 'app/ui_service',
         'engine/vm_core', 'engine/vm_collision', 'engine/vm_ops', 'engine/vm_ops_compare', 'engine/vm_ops_logic',
         'engine/vm_ops_sound', 'engine/vm_anim', 'debug/watch', 'debug/probes', 'debug/probes_frame',
         'debug/probes_video', 'debug/probes_vik', 'debug/probes_hud', 'debug/probes_camera', 'debug/probes_text',
         'debug/probes_ladder', 'debug/probes_load', 'debug/probes_input', 'debug/probes_level', 'debug/probes_vm',
         'debug/invariants', 'v2_ail', 'engine/vm_ops_text', 'engine/memory', 'engine/vm_gen', 'engine/watch',
         'v2_render_funcs', 'compose']

# (file, a piece of the line as it stands in the source): why this line may address the image
EXCEPTIONS = [
    (ENGINE + 'resources.cpp', 'return v2_read_chunk(g, chunk_id, g.ds + dest_off, 0x10000u - dest_off);',
     "the archive's reader takes its destination as a pointer; this is the one that lies in the DS"),
    (ENGINE + 'level.cpp', 'size_t read = fread(v2_vm_shadow_ds, 1, V2_VM_SHADOW_SIZE, f);',
     "the image's own load from ds_static.bin, before the carrier is bound to it"),
    (ENGINE + 'input.cpp', '__atomic_or_fetch(reinterpret_cast<uint16_t*>(v2_vm_shadow_ds + DS_INPUT_ACCUM),',
     "test mode's window thread sets a key's bit in the keyboard word atomically (see the comment there)"),
    (ENGINE + 'input.cpp', '__atomic_and_fetch(reinterpret_cast<uint16_t*>(v2_vm_shadow_ds + DS_INPUT_ACCUM),',
     "the same for a key's release"),
    (SDL + 'debug/probes.cpp', 'v2_hw_wp_arm(v2_vm_shadow_ds + off, lbl);',
     "a hardware watchpoint watches memory: the image's byte at the offset V2_WP_SHADOW_EARLY names"),
    (SDL + 'debug/probes.cpp', 'v2_hw_wp_arm(v2_vm_shadow_ds + offset, label);',
     "the same at an offset a writer hunt names (v2_hw_wp_arm_ds)"),
    (ENGINE + 'memory.cpp', 'uint8_t v2_vm_shadow_ds[V2_VM_SHADOW_SIZE];', "the image's own definition"),
    (ENGINE + 'memory.h', 'extern uint8_t v2_vm_shadow_ds[V2_VM_SHADOW_SIZE];', "and its declaration"),
    (SDL + 'compose.cpp', 'memcpy(snap.ds, g.ds, DS_SIZE);',
     "the snapshot of a page flip: the state as it stood then, kept as a copy of the image"),
    (SDL + 'v2_render_funcs.cpp', 'if (FILE* f = fopen(path, "wb")) { fwrite(g_game.ds, 1, 0x10000u, f); fclose(f); }',
     "V2_DSHASH_DUMP: the DS of a publish as a file, for a compare of two builds"),
    (SDL + 'v2_render_funcs.cpp', 'FILE* fd = fopen(p2, "wb"); if (fd) { fwrite(g_game.ds, 1, 0x10000, fd); fclose(fd); } } }',
     "V2_FLIP_DSDUMP: the same at a page flip"),
    (SDL + 'debug/probes_frame.cpp', 'if (f) { fwrite(v2_vm_shadow_ds, 1, 0x10000, f); fclose(f); dumped = 1; }',
     "V2_GS_DUMP_DS: the live DS once, for the layout's research"),
]

# (file, function): why this function of a moved file takes the image's pointer
POINTER_TAKERS = [
    (SDL + 'net/coop_engine.cpp', 'coop_ds_u16',
     "a DS word past the co-op's view hook, for the hook itself: the views call it with their image's pointer"),
    (SDL + 'net/coop_engine.cpp', 'v2_coop_in_window',
     "the despawn window's test, which the hook runs on that pointer"),
]

PTR_NAME = r'(?:s|shadow|ds)'
# a state by the names the sources give one; a VM's is vm.g, a snapshot's cur.state / prev->state, the compositor's
# working copy `work`
STATE_NAME = r'(?:g|g_game|w|scratch|replay|work|state)'
OWNER = r'(?:\w+(?:\.|->))?'
IMAGE = r'(?:\b' + OWNER + STATE_NAME + r'\.ds\b|\bv2_vm_shadow_ds\b)'   # a state's image, a VM's (vm.g.ds), the game's own by its global
PARAM = re.compile(r'\b(\w+)\s*\(\s*(?:const\s+)?uint8_t\s*\*\s*(?:/\*\s*)?' + PTR_NAME + r'\b(?:\s*\*/)?\s*[,)]')
BRIDGE = re.compile(r'^\s*inline\b[^\n(]*?\b(\w+)\s*\(\s*(?:const\s+)?uint8_t\s*\*\s*s\b[^\n]*\{\s*(?:const\s+)?GameState\s+g\{')
VIEW = re.compile(r'\bv2gs\s*\(\s*(?:' + PTR_NAME + r'|' + OWNER + STATE_NAME + r'\.ds|v2_vm_shadow_ds)\s*\)')
ADDRESSED = [
    (re.compile(r'\b(ld16u|ld16s|ld32u|ld32s|st16|st32|ld16u_wrap|st16_wrap)\s*\(\s*' + IMAGE), 'a word helper on the image'),
    (re.compile(IMAGE + r'\s*\['), 'an index into the image'),
    (re.compile(r'\b(memset|memcpy|memmove|fread)\s*\(\s*' + IMAGE), 'a bulk store into the image'),
    (re.compile(IMAGE + r'\s*[+-](?![+\-=>])'), 'pointer arithmetic on the image'),
    (re.compile(r'\buint8_t\s*\*\s*(?:const\s+)?\w+\s*=\s*' + IMAGE + r'\s*;'), 'a local pointer to the image'),
    (re.compile(r'\b(memcpy|memmove)\s*\([^;]*?,\s*' + IMAGE + r'\s*,'), 'the image copied whole'),
    (re.compile(r'\bfwrite\s*\(\s*' + IMAGE), 'the image written out'),
]
STATE_ARG = re.compile(r'(?:' + STATE_NAME + r'|\w+\.g|\w+(?:\.|->)state|v2_render_state)$')
GENERATED = re.compile(r'\bvm\.(?:shadow|ds)\b|\bv2gs\s*\(')


def code_of(text):
    """The text with its comments and string literals blanked: the same lines, the same columns' worth of code."""
    text = re.sub(r'/\*.*?\*/', lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text, flags=re.S)
    text = re.sub(r'"(?:[^"\\\n]|\\.)*"', '""', text)
    return '\n'.join(re.sub(r'//.*$', '', line) for line in text.split('\n'))


def excepted(path, line, exceptions):
    return any(path == f and piece in line for f, piece, _ in exceptions)


def check(sources, moved=None, exceptions=None, pointer_takers=None):
    """The violations, as texts, with the count of moved files read and of pointer overloads found.
    sources: path (from the repository root) -> text, the port's sources."""
    moved = MOVED if moved is None else moved
    exceptions = EXCEPTIONS if exceptions is None else exceptions
    takers = {(f, name) for f, name, _ in (POINTER_TAKERS if pointer_takers is None else pointer_takers)}
    errors = []
    files = [SDL + m + ext for m in moved for ext in ('.cpp', '.h') if SDL + m + ext in sources]
    for path in files:
        raw = sources[path].split('\n')
        code = code_of(sources[path]).split('\n')
        params = code_of(re.sub(r'/\*\s*(' + PTR_NAME + r')\s*\*/', r'\1', sources[path])).split('\n')   # (uint8_t* /*s*/) is a parameter too
        for i, line in enumerate(code):
            where = '%s:%d' % (path, i + 1)
            if not BRIDGE.match(line):
                m = PARAM.search(params[i])
                if m and (path, m.group(1)) not in takers:
                    errors.append('%s: %s takes the DS as a pointer' % (where, m.group(1)))
            if VIEW.search(line):
                errors.append("%s: a view of the game's DS built by hand: %s" % (where, VIEW.search(line).group(0)))
            if excepted(path, raw[i], exceptions):
                continue
            for rx, what in ADDRESSED:
                if rx.search(line):
                    errors.append('%s: %s: %s' % (where, what, raw[i].strip()[:100]))
                    break
    # 4: the pointer overloads and their callers
    stripped = {}
    overloads = 0
    for path in sorted(p for p in sources if p.startswith(SDL) and p.endswith('.h')):
        for i, line in enumerate(sources[path].split('\n')):
            m = BRIDGE.match(line)
            if not m:
                continue
            overloads += 1
            name = m.group(1)
            needed = False
            for other, text in sources.items():
                if other == path or name not in text:
                    continue
                if other not in stripped:
                    stripped[other] = code_of(text)
                for c in re.finditer(r'\b' + re.escape(name) + r'\b(\s*\(\s*([^,()]*))?', stripped[other]):
                    if c.group(1) is None:
                        needed = True                       # named, not called: a function pointer
                    else:
                        arg = c.group(2).strip()
                        if re.match(r'(?:const\s+)?(?:GameState|uint8_t)\b', arg):
                            continue                        # a declaration or the definition
                        if not STATE_ARG.match(arg):
                            needed = True
                    if needed:
                        break
                if needed:
                    break
            if not needed:
                errors.append('%s:%d: the pointer overload of %s has no caller that passes a pointer' % (path, i + 1, name))
    # 5: the generated executors
    for path in sorted(p for p in sources if p.startswith(SDL + 'gen/') and p.endswith('.gen.inc')):
        m = GENERATED.search(sources[path])
        if m:
            errors.append('%s:%d: a generated executor names the image: %s'
                          % (path, sources[path].count('\n', 0, m.start()) + 1, m.group(0)))
    return errors, len(files), overloads


def read_tree():
    out = {}
    for pat in ('src/sdl/**/*.cpp', 'src/sdl/**/*.h', 'src/sdl/**/*.inc'):
        for f in glob.glob(os.path.join(ROOT, pat), recursive=True):
            rel = os.path.relpath(f, ROOT)
            if '/third_party/' in rel:
                continue
            with open(f, encoding='utf-8', errors='replace') as fh:
                out[rel] = fh.read()
    return out


def main():
    errors, n_files, n_overloads = check(read_tree())
    for e in errors:
        print(e)
    if errors:
        print('%d violation(s)' % len(errors))
        return 1
    print('state_access_check: %d files of %d modules, %d pointer overloads, 0 violations' % (n_files, len(MOVED), n_overloads))
    return 0


if __name__ == '__main__':
    sys.exit(main())
