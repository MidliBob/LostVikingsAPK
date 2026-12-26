#!/usr/bin/env bash
# tests/stale_flip_check.sh — a flip shown late is the flip as it was captured.
#
# The game thread publishes a snapshot at every page flip and runs on; the presenter composes the snapshots it
# shows in its own time. So a composition is a function of its snapshot alone: whatever a pass reads — the DS, the
# render map, the page's records and their sprite bytes, the tile graphics and masks, the parallax layer, the
# language bank — is the flip's own copy, not the game's state of the moment. A pass that reads the game's state
# instead paints something else as soon as the game has moved on, and reads memory the game thread writes.
#
# V2_STALE_PASS=1 makes the presenter's everyday situation certain: at every flip the game thread composes the
# flip before it once more and compares the frame, index for index, with the frame the same snapshot gave when it
# was captured. Each flip that comes out differently is a V2-STALE-DIFF line; V2-STALE counts the flips compared.
#
# The scenes:
#   canon    — a canon replay (REPLAY, default level1): the intro and the first level. The intro's last scene
#              piles up over 800 records on a page; when every record carried its own copy of its sprite bytes the
#              records' arena overflowed there, and a record without bytes was painted from the live bank — from
#              the next level's, at the level's load
#   scene53  — the Prehistoria interlude of the content pack: the same overflow from its 180th frame on, the
#              walking viking painted with a later frame of his animation. Its pages' lists must also stay
#              below a thousand records (V2_PL_HIST): they hold a few hundred — but a page-to-page copy of a
#              sprite that stood partly above the map never died, three or four more of them came with every
#              frame, and from frame 162 on a full list was dropping its oldest records
#   title    — the content pack's title in Japanese, the language switched four times while the title's menu is up
#              (V2_TEST_LANGUAGE), then on into the demo and back twice: the flips before a switch are painted with
#              the bank they were written under, the flips before a level's load with that level's tiles and
#              parallax layer
# The two content scenes are skipped without a content pack that has the language banks.
#
# Needs: a game build (BIN, default ./vikings — make), DATA.DAT; content/ for the content scenes (make content
# with the collection's locale.strings at hand).
#   bash tests/stale_flip_check.sh
#   SCENES=canon REPLAY=level2 bash tests/stale_flip_check.sh
set -u
export V2_CONTENT=0   # the pack is given explicitly below (the store and the image of ONE tree)
BIN=${BIN:-vikings}
REPLAY=${REPLAY:-level1}
SCENES=${SCENES:-canon scene53 title}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
CONTENT=${CONTENT:-$ROOT/content}
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$ROOT/DATA.DAT" ]; then echo "SKIP: no DATA.DAT in $ROOT"; exit 0; fi
D=$(mktemp -d /tmp/lv_stale_XXXXXX)
ln -s "$ROOT/$BIN" "$D/vikings"
for f in ds_static.bin exe_static.bin vikings_keymap.cfg DATA.DAT; do ln -s "$ROOT/$f" "$D/$f"; done
printf '300 KD SPACE\n302 KU SPACE\n' > "$D/title.inp"     # the title scene: a key opens the menu
fail=0
verdict() {   # verdict <scene> <status>: the run's status, the flips compared and the ones that differ
    local log="$D/run_$1.log" n
    n=$(grep -a -c 'V2-STALE-DIFF' "$log")
    if [ "$2" != 0 ]; then echo "FAIL: $1 — the run ended with $2 (see $log)"; fail=1; return; fi
    if ! grep -a -q 'V2-STALE: ' "$log"; then echo "FAIL: $1 — no flip was compared (see $log)"; fail=1; return; fi
    if [ "$n" != 0 ]; then
        echo "FAIL: $1 — $n flip(s) composed differently when composed again (see $log):"
        grep -a 'V2-STALE-DIFF' "$log" | head -5
        fail=1; return
    fi
    echo "PASS: $1 — $(grep -a 'V2-STALE: ' "$log" | tail -1 | sed 's/^V2-STALE: //')"
}
content_run() {   # content_run <scene> <level> <frames> <language steps> [replay]: one scene of the content pack in Japanese
    printf 'language=ja\n' > "$D/v2_options.cfg"
    ( cd "$D" && env V2_STALE_PASS=1 V2_PL_HIST=1000 SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_START_LEVEL="$2" \
        V2_ASSETS_DIR="$CONTENT/.compiled" V2_EXE_STATIC="$CONTENT/exe_static.bin" V2_TEST_LANGUAGE="$4" \
        timeout -k 5 900 ./vikings ${5:+--replay-input="$5"} --max-frames="$3" > "$D/run_$1.log" 2>&1 )
    verdict "$1" $?
}
for scene in $SCENES; do
    case "$scene" in
    canon)
        inp="$ROOT/tests/replays/$REPLAY.inp"
        if [ ! -f "$inp" ]; then echo "FAIL: canon — no replay $inp"; fail=1; continue; fi
        frames=6000; [ -f "$ROOT/tests/replays/$REPLAY.frames" ] && frames=$(cat "$ROOT/tests/replays/$REPLAY.frames")
        printf '# options\n' > "$D/v2_options.cfg"
        ( cd "$D" && env V2_STALE_PASS=1 SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_VIEW_W=320 \
            timeout -k 5 900 ./vikings --replay-input="$inp" --max-frames="$frames" > "$D/run_canon.log" 2>&1 )
        verdict canon $?
        ;;
    scene53|title)
        if [ ! -f "$CONTENT/.compiled/0768.bin" ]; then echo "SKIP: $scene — no content pack with language banks at $CONTENT (make content with locale.strings + lv_snes_strings.json beside DATA.DAT)"; continue; fi
        if [ "$scene" = scene53 ]; then
            content_run scene53 53 900 ''
            if grep -a -q 'V2-PL-HIST' "$D/run_scene53.log"; then
                echo "FAIL: scene53 — a page's list reached a thousand records: $(grep -a 'V2-PL-HIST' "$D/run_scene53.log" | head -1 | cut -c1-110)"; fail=1
            fi
        else
            content_run title 39 2600 '330:ko,360:zh-CN,390:zh-TW,420:ja' title.inp
            n=$(grep -a -c 'V2-LOCALE: .* active' "$D/run_title.log")
            if [ "$n" -lt 5 ]; then echo "FAIL: title — $n language activation(s) in the log, the scene's four switches did not happen (see $D/run_title.log)"; fail=1; fi
        fi
        ;;
    *) echo "FAIL: unknown scene $scene"; fail=1 ;;
    esac
done
if [ $fail = 0 ]; then rm -rf "$D"; echo "stale_flip_check: all PASS"; else echo "stale_flip_check: FAIL (stand kept: $D)"; fi
exit $fail
