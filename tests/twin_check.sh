#!/usr/bin/env bash
# tests/twin_check.sh — a running game is its state and its engine: a second engine of the process, given what the
# first one was answered by the host, stands where the first one stands.
#
# V2_TWIN=1 (engine/loop.cpp) makes a second engine beside the game's own — a state, the level's segments, a frame,
# pages, a shadow VGA, a sound driver and the co-op players' words, none of them the game's — and runs the game on
# it as well: the entry, and after every frame of the game the same frame. The twin has no devices: the keys and
# the other players' pads it is given from a tape of what the game's engine was answered (engine/host.h), it
# publishes nothing and its driver plays into a silent chip. At the entry and after every frame the two are
# compared — every byte of the DS, the level's segments, the shadow VGA and its DAC, the HUD band, the pages' tile
# words and erase epochs, the timbre cache, the players' words, the engines' own words — and the tape must be
# spent. A difference ends the run (V2-TWIN: DIVERGE ...): something a frame reads or stores is not the
# instance's.
#
# The scenes:
#   canon  — every replay of tests/replays (or REPLAYS="level1 intro ..."): the run must end as it does without
#            the twin — no difference found at the entry or after any frame — and the game's own DS hash at every
#            publish (V2_DSHASH) must be what the same replay gives without the twin: the twin beside it changes
#            nothing of the game
#   coop   — the three-player replays of tests/coop, the same way: the players' words and cameras are the
#            engine's, their pads come from the tape; the end state must name its players (the co-op was on)
#   poke   — the comparison is alive: with V2_TWIN_POKE=<n> one bit of the twin's DS is turned after its n-th
#            frame, and the run must end there with the difference named
#
# Needs: a game build (BIN, default ./vikings — make), DATA.DAT.
#   bash tests/twin_check.sh
#   SCENES=canon REPLAYS="level1 level2" JOBS=2 bash tests/twin_check.sh
set -u
export V2_CONTENT=0
BIN=${BIN:-vikings}
SCENES=${SCENES:-canon coop poke}
JOBS=${JOBS:-4}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$ROOT/DATA.DAT" ]; then echo "SKIP: no DATA.DAT in $ROOT"; exit 0; fi
D=$(mktemp -d /tmp/lv_twin_XXXXXX)
BINP=$(readlink -f "$ROOT/$BIN")
REPLAYS=${REPLAYS:-$(cd "$ROOT/tests/replays" && ls *.inp | sed 's/\.inp$//' | tr '\n' ' ')}
COOP_REPLAYS=${COOP_REPLAYS:-$(cd "$ROOT/tests/coop" 2>/dev/null && ls *.inp 2>/dev/null | sed 's/\.inp$//' | tr '\n' ' ')}
export ROOT D BINP
run_one() {   # run_one <replays dir> <replay> <tag> <twin: 1 | ""> [more environment...]: one replay through the game build, as the capture runs it
    local dir=$1 name=$2 tag=$3 twin=$4; shift 4
    local F=6000; [ "$dir" = tests/coop ] && F=900
    [ -f "$ROOT/$dir/$name.frames" ] && F=$(cat "$ROOT/$dir/$name.frames")
    ( cd "$ROOT" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_AIL_FRAME_TICKS=1 V2_DSHASH=1 \
        V2_GOLDEN_DUMP="$D/$name.$tag.txt" ${twin:+V2_TWIN=$twin} "$@" \
        timeout -k 5 900 "$BINP" --replay-input="$dir/$name.inp" --max-frames="$F" > "$D/$name.$tag.log" 2>&1 )
    echo $? > "$D/$name.$tag.rc"
}
export -f run_one
judge() {   # judge <replay>: the run with the twin against the run without it; prints why it fails, nothing if it does not
    local name=$1 log="$D/$1.twin.log" rc rc0 verdict
    rc=$(cat "$D/$name.twin.rc"); rc0=$(cat "$D/$name.solo.rc")
    if [ "$rc" != 0 ]; then echo "the run with the twin ended with $rc"; return; fi
    if [ "$rc0" != 0 ]; then echo "the run without the twin ended with $rc0"; return; fi
    if grep -a -q 'V2-TWIN: DIVERGE\|have parted' "$log"; then grep -a 'V2-TWIN: DIVERGE\|have parted' "$log" | head -1; return; fi
    if ! grep -a -q 'V2-TWIN: armed' "$log"; then echo "the twin was not armed"; return; fi
    if ! grep -a -q 'V2-TWIN: the entry' "$log"; then echo "the entry was not compared"; return; fi
    # the hashes are joined by their publish number: a line that another thread's output ran into is missing on
    # one side (two threads write the log), which is no difference of the game's
    verdict=$(awk '{ sub(/\r$/, "") }
                   FNR == NR { if ($1 == "V2-DSHASH") solo[$3] = $4; next }
                   $1 == "V2-DSHASH" { n++; if ($3 in solo) { common++; if (solo[$3] != $4) { bad++; if (!first) first = $2 " " $3 } } }
                   END { printf "%d %d %d %s", n + 0, common + 0, bad + 0, first }' "$D/$name.solo.log" "$log")
    set -- $verdict
    if [ "$1" = 0 ]; then echo "no DS hash was printed"; return; fi
    if [ "$3" != 0 ]; then echo "the game's DS hashes with the twin beside it are not the ones without it: $3 of $2 publishes differ, the first at $4 $5"; return; fi
    if [ "$2" -lt $(( $1 - $1 / 50 - 2 )) ]; then echo "only $2 of the $1 publishes with the twin are found in the run without it"; return; fi
}
fail=0
for scene in $SCENES; do
    case "$scene" in
    canon|coop)
        if [ "$scene" = canon ]; then dir=tests/replays; list=$REPLAYS; else dir=tests/coop; list=$COOP_REPLAYS; fi
        if [ -z "$list" ]; then echo "SKIP: $scene — no replays in $dir"; continue; fi
        export dir
        for name in $list; do echo "$name"; done | xargs -P "$JOBS" -I{} bash -c 'run_one "$dir" {} twin 1; run_one "$dir" {} solo ""'
        n=0; bad=0; frames=0
        for name in $list; do
            n=$((n + 1))
            why=$(judge "$name")
            if [ -z "$why" ] && [ "$scene" = coop ] && ! grep -a -q '^coop players=[23]' "$D/$name.twin.txt"; then why="the end state names no players: the co-op was not on"; fi
            if [ -n "$why" ]; then bad=$((bad + 1)); echo "FAIL: $scene $name — $why (see $D/$name.twin.log)"; continue; fi
            # the twin is compared after every frame of the game and reports its 1st frame and every 256th (a run
            # that ends inside its first frame — a quit at the title — has the entry alone)
            last=$(grep -a 'V2-TWIN: [0-9]* frames' "$D/$name.twin.log" | tail -1 | sed 's/^V2-TWIN: \([0-9]*\) frames.*/\1/')
            frames=$((frames + ${last:-0}))
        done
        if [ "$bad" = 0 ]; then echo "PASS: $scene — $n replays, the twin stands where the game stands (over $frames frames by its last reports), the game's DS hashes are the ones without the twin"
        else fail=1; fi
        ;;
    poke)
        run_one tests/replays level1 poke 1 V2_TWIN_POKE=300
        log="$D/level1.poke.log"; rc=$(cat "$D/level1.poke.rc")
        if [ "$rc" = 0 ]; then echo "FAIL: poke — the run went on past a twin whose DS was changed (see $log)"; fail=1
        elif ! grep -a -q 'V2-TWIN: DIVERGE at the frame.s end.*the DS differs in 1 bytes, the first at 0044' "$log"; then
            echo "FAIL: poke — the run ended with $rc without naming the byte (see $log):"; grep -a 'V2-TWIN' "$log" | tail -3; fail=1
        else echo "PASS: poke — $(grep -a 'V2-TWIN: DIVERGE' "$log" | head -1 | sed 's/^V2-TWIN: //')"; fi
        ;;
    *) echo "FAIL: no scene '$scene'"; fail=1 ;;
    esac
done
[ "$fail" = 0 ] && rm -rf "$D"
exit $fail
