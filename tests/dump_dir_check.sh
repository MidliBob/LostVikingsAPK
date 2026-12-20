#!/usr/bin/env bash
# tests/dump_dir_check.sh — where the dumps the sources name themselves go (src/sdl/debug/dumps.h): the directory
# V2_DUMP_DIR names, without it the system's temporary directory (TMPDIR, /tmp without that one). A stand that
# reads a dump back — the level editor's playtest takes its frame snapshot this way — sets V2_DUMP_DIR to a
# directory of its own, so the answer must hold.
#
# The frame snapshot (V2_LADDER_SNAP=<frame>: ladder_f<frame>.ppm and .idx, the frame and the one after it) is
# the dump asked for; the attract chain (tests/replays/attract.inp, no input) on the game binary under SDL's
# dummy drivers, three short runs:
#   1. V2_DUMP_DIR=<dir>           the four files are in <dir>, and the run's own line names them there;
#   2. V2_DUMP_DIR=<dir>/ TMPDIR=… a separator at the end changes nothing, and V2_DUMP_DIR goes before TMPDIR;
#   3. TMPDIR=<dir> alone          the files are in TMPDIR.
#
# Needs: the game build (BIN, default ./vikings — make), DATA.DAT beside it.
#   bash tests/dump_dir_check.sh
set -u
export V2_CONTENT=0   # the canon content: never the content/ pack of the repo root (v2_main.cpp)
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${BIN:-vikings}
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$ROOT/DATA.DAT" ]; then echo "SKIP: no DATA.DAT beside $BIN"; exit 0; fi
D=$(mktemp -d /tmp/lv_dumpdir_XXXXXX)
ln -s "$ROOT/$BIN" "$D/vikings"; ln -s "$ROOT/ds_static.bin" "$D/ds_static.bin"; ln -s "$ROOT/exe_static.bin" "$D/exe_static.bin"
ln -s "$ROOT/vikings_keymap.cfg" "$D/vikings_keymap.cfg"; ln -s "$ROOT/DATA.DAT" "$D/DATA.DAT"
printf '# options\n' > "$D/v2_options.cfg"
FRAME=40
run() {   # run <name> <VAR=value...>: one short run with the snapshot asked, the given variables on top
    local name=$1; shift
    ( cd "$D" && env -u V2_DUMP_DIR -u TMPDIR SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_VIEW_W=320 \
        V2_LADDER_SNAP=$FRAME "$@" \
        timeout -k 5 120 ./vikings --replay-input="$ROOT/tests/replays/attract.inp" --max-frames=$((FRAME + 20)) > "$name.log" 2>&1; echo $? > "$name.rc" )
}
fail() { echo "FAIL: $1 (see $D)"; exit 1; }
has_all() {   # has_all <dir>: the four files of the snapshot are there and not empty
    local f
    for f in "ladder_f$FRAME.ppm" "ladder_f$FRAME.idx" "ladder_f$((FRAME + 1)).ppm" "ladder_f$((FRAME + 1)).idx"; do
        [ -s "$1/$f" ] || return 1
    done
}
mkdir "$D/a" "$D/b" "$D/c" "$D/t"

run one V2_DUMP_DIR="$D/a"
[ "$(cat "$D/one.rc")" = 0 ] || fail "run 1 ended with $(cat "$D/one.rc")"
has_all "$D/a" || fail "V2_DUMP_DIR=$D/a: the snapshot is not there"
grep -a -q "LADDER-SNAP\[f$FRAME\] $D/a/ladder_f$FRAME.ppm" "$D/one.log" || fail "run 1 does not name its file in V2_DUMP_DIR"

run two V2_DUMP_DIR="$D/b/" TMPDIR="$D/t"
[ "$(cat "$D/two.rc")" = 0 ] || fail "run 2 ended with $(cat "$D/two.rc")"
has_all "$D/b" || fail "V2_DUMP_DIR=$D/b/ (a separator at its end): the snapshot is not there"
[ -z "$(ls "$D/t")" ] || fail "V2_DUMP_DIR set, and files appeared in TMPDIR: $(ls "$D/t" | tr '\n' ' ')"
grep -a -q "LADDER-SNAP\[f$FRAME\] $D/b/ladder_f$FRAME.ppm" "$D/two.log" || fail "run 2 names its file with the separator doubled or lost"

run three TMPDIR="$D/c"
[ "$(cat "$D/three.rc")" = 0 ] || fail "run 3 ended with $(cat "$D/three.rc")"
has_all "$D/c" || fail "TMPDIR=$D/c without V2_DUMP_DIR: the snapshot is not there"

echo "PASS: the frame snapshot went to V2_DUMP_DIR (with and without a separator at its end, before TMPDIR) and to TMPDIR without it"
rm -rf "$D"
exit 0
