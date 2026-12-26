#!/usr/bin/env bash
# tests/bundle_dir_check.sh — the game finds what it ships with from wherever it is started, and says so when a
# file is not there.
#
# A release bundle is one directory: the binary, DATA.DAT put beside it, and the two images of the original's
# static data — ds_static.bin, its data segment, and exe_static.bin, the executable's image with the text
# segment. The archive was looked for in the working directory and then beside the binary; the two images in
# the working directory alone. A game started from anywhere else — a desktop launcher, a shell standing in
# another directory — found the archive and not the images: the startup printed a line, went on with an empty
# data segment, and the window stayed black with the frame counter running (or the text renderer hung on the
# missing text segment).
#
# The scenes, on the game build under SDL's dummy drivers:
#   elsewhere   the bundle in one directory, the game started from another, empty one: it runs its frames and
#               ends by itself
#   no_ds       a bundle without ds_static.bin: the game ends at once with status 1 and names the file
#   no_exe      a bundle without exe_static.bin: likewise
#
# Needs: the game build (BIN, default ./vikings — make), DATA.DAT.
#   bash tests/bundle_dir_check.sh
#   SCENES=elsewhere bash tests/bundle_dir_check.sh
set -u
export V2_CONTENT=0   # the canon's content: no pack is looked for beside the binary
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${BIN:-vikings}
SCENES=${SCENES:-elsewhere no_ds no_exe}
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
D=$(mktemp -d /tmp/lv_bundle_XXXXXX)
RUN="SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_AIL_FRAME_TICKS=1"
fail=0

# bundle <dir> [file to leave out]: the binary is a copy — the directory of the executable is that of the file
# itself, a link would lead back into the tree
bundle() {
    mkdir -p "$1"
    cp "$ROOT/$BIN" "$1/vikings"
    ln -s "$ROOT/DATA.DAT" "$1/DATA.DAT"
    for f in ds_static.bin exe_static.bin vikings_keymap.cfg; do
        [ "$f" = "${2:-}" ] || cp "$ROOT/$f" "$1/$f"
    done
}

for scene in $SCENES; do
    case "$scene" in
    elsewhere)
        bundle "$D/bundle"; mkdir -p "$D/elsewhere"
        ( cd "$D/elsewhere" && env $RUN timeout -k 5 300 "$D/bundle/vikings" --max-frames=300 > "$D/elsewhere.log" 2>&1 )
        rc=$?
        if [ $rc -ne 0 ]; then echo "FAIL: elsewhere — the game started from another directory ended with $rc (see $D/elsewhere.log)"; fail=1
        elif ! grep -a -q 'max-frames reached' "$D/elsewhere.log"; then echo "FAIL: elsewhere — the game did not run to its last frame (see $D/elsewhere.log)"; fail=1
        elif grep -a -q 'cannot open ds_static.bin\|exe_static.bin not found' "$D/elsewhere.log"; then
            echo "FAIL: elsewhere — an image beside the binary was not found: $(grep -a -m1 'cannot open ds_static.bin\|exe_static.bin not found' "$D/elsewhere.log" | cut -c1-120)"; fail=1
        else echo "PASS: elsewhere — started from another directory, the game found its images beside the binary and ran 300 frames"
        fi
        ;;
    no_ds|no_exe)
        missing=ds_static.bin; [ "$scene" = no_exe ] && missing=exe_static.bin
        bundle "$D/$scene" "$missing"
        ( cd "$D/$scene" && env $RUN timeout -k 5 60 ./vikings --max-frames=300 > "$D/$scene.log" 2>&1 )
        rc=$?
        if [ $rc -ne 1 ]; then echo "FAIL: $scene — without $missing the game ended with $rc, not with 1 (124 = it ran on until the timeout; see $D/$scene.log)"; fail=1
        elif ! grep -a -q "$missing" "$D/$scene.log"; then echo "FAIL: $scene — the exit does not name $missing (see $D/$scene.log)"; fail=1
        elif grep -a -q 'max-frames reached' "$D/$scene.log"; then echo "FAIL: $scene — the game ran its frames without $missing (see $D/$scene.log)"; fail=1
        else echo "PASS: $scene — without $missing the game ends with status 1: $(grep -a -m1 "$missing" "$D/$scene.log" | cut -c1-110)"
        fi
        ;;
    *) echo "FAIL: unknown scene $scene"; fail=1 ;;
    esac
done
if [ $fail = 0 ]; then rm -rf "$D"; echo "bundle_dir_check: all PASS"; else echo "bundle_dir_check: FAIL (stand kept: $D)"; fi
exit $fail
