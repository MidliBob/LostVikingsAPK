#!/usr/bin/env bash
# tests/state_text_items_check.sh — the state image carries the text items of a wide-glyph language.
#
# A language with 16-px glyphs (ja, zh-CN, ko) keeps a menu's or a box's text beside the DS: the cells hold spaces
# and the text is an item of the game thread's list (src/sdl/app/locale.h), painted over them. The state image
# held the cells and not the items, and a world restored with its menu open showed the menu without its lines.
#
# The scene: the title in Japanese under SDL's dummy drivers. A key at frame 300 opens the menu (NEW GAME /
# PASSWORD / QUIT TO DOS); the debug SAVE is asked for at UI tick 350, the menu open; left alone the menu runs
# out into the attract demo — its cells and its items are gone by frame 550; the debug LOAD at tick 650 brings
# the saved world back. The frame published after the load must be the frame published after the save, pixel
# for pixel: the first flip of game frame 352 against the first flip of game frame 652 (V2_FLIP_DUMP — the game
# thread's own frames, the same in every run; two runs, one frame range each).
#
# Needs: a game build (BIN, default ./vikings — make), content/ with the language banks (make content with the
# collection's locale.strings at hand — otherwise SKIP), python3.
#   bash tests/state_text_items_check.sh
set -u
export V2_CONTENT=0   # the pack is given explicitly below (the store and the image of ONE tree)
BIN=${BIN:-vikings}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
CONTENT=${CONTENT:-$ROOT/content}
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$CONTENT/.compiled/0768.bin" ]; then echo "SKIP: no content pack with language banks at $CONTENT (make content with locale.strings + lv_snes_strings.json beside DATA.DAT)"; exit 0; fi
D=$(mktemp -d /tmp/lv_txti_XXXXXX)
ln -s "$ROOT/$BIN" "$D/vikings"; ln -s "$ROOT/ds_static.bin" "$D/ds_static.bin"; ln -s "$ROOT/vikings_keymap.cfg" "$D/vikings_keymap.cfg"
printf '300 KD SPACE\n302 KU SPACE\n' > "$D/title.inp"     # a key opens the menu
printf 'language=ja\n' > "$D/v2_options.cfg"
fail=0
run_range() {   # run_range <name> <from>-<to>: the scene once, the flips of that game-frame range into $D/<name>
    mkdir -p "$D/$1"; rm -f "$D/v2_save_1.state"
    ( cd "$D" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_START_LEVEL=39 \
        V2_ASSETS_DIR="$CONTENT/.compiled" V2_EXE_STATIC="$CONTENT/exe_static.bin" \
        V2_UI_TESTSAVE=350:1 V2_UI_TESTLOAD=650:1 V2_FLIP_DUMP="$D/$1:$2" \
        timeout -k 5 300 ./vikings --debug --replay-input=title.inp --max-frames=700 > "$D/run_$1.log" 2>&1 )
    local rc=$?
    [ $rc = 0 ] || { echo "FAIL: the run of $1 ended with $rc (see $D/run_$1.log)"; fail=1; }
    grep -a -q 'V2-STATE: saved ' "$D/run_$1.log" || { echo "FAIL: $1 — the state was not saved (see $D/run_$1.log)"; fail=1; }
    grep -a -q 'V2-STATE: v2_save_1.state: ' "$D/run_$1.log" || { echo "FAIL: $1 — the state was not loaded (see $D/run_$1.log)"; fail=1; }
}
run_range saved 352-352
run_range loaded 652-652
A=$(ls "$D/saved"/flip_*_f352.ppm 2>/dev/null | head -1); B=$(ls "$D/loaded"/flip_*_f652.ppm 2>/dev/null | head -1)
if [ -z "$A" ] || [ -z "$B" ]; then echo "FAIL: no flip of frame 352 or of frame 652 was dumped (see $D)"; fail=1; fi
if [ $fail = 0 ]; then
    python3 - "$A" "$B" <<'EOF' || fail=1
import sys
def read_ppm(p):
    d = open(p, "rb").read(); parts = []; i = 0
    while len(parts) < 4:
        while d[i:i+1].isspace(): i += 1
        if d[i:i+1] == b"#":
            while d[i:i+1] not in (b"\n", b""): i += 1
            continue
        j = i
        while not d[j:j+1].isspace(): j += 1
        parts.append(d[i:j]); i = j
    assert parts[0] == b"P6", "P6 expected"
    w, h = int(parts[1]), int(parts[2]); i += 1
    return w, h, d[i:i + w * h * 3]
wa, ha, a = read_ppm(sys.argv[1]); wb, hb, b = read_ppm(sys.argv[2])
if (wa, ha) != (wb, hb): print("FAIL: the two frames differ in size"); sys.exit(1)
# the menu's lines stand at x 100..320, y 108..160 of the 320-px frame (tests/locale_box.sh, the title scene): the
# saved frame must have them — a scene without its text would compare equal for nothing
text = {a[(y * wa + x) * 3:(y * wa + x) * 3 + 3] for y in range(108, 160) for x in range(100, 320)}
if len(text) < 2: print("FAIL: the saved frame has no menu text (one colour in the menu's area)"); sys.exit(1)
bad = [(i // 3 % wa, i // 3 // wa) for i in range(0, len(a), 3) if a[i:i+3] != b[i:i+3]]
if bad:
    xs = [x for x, y in bad]; ys = [y for x, y in bad]
    print("FAIL: the frame after the load differs from the frame after the save in %d pixels (x %d..%d, y %d..%d) — the menu without its lines?" % (len(bad), min(xs), max(xs), min(ys), max(ys)))
    sys.exit(1)
print("PASS: the frame after the load is the frame after the save (%dx%d, the menu's lines in it)" % (wa, ha))
EOF
fi
if [ $fail = 0 ]; then rm -rf "$D"; echo "state_text_items_check: all PASS"; else echo "state_text_items_check: FAIL (stand kept: $D)"; fi
exit $fail
