#!/bin/bash
# tests/judge_alive.sh — the canon judge still judges.
#
# The test build compares the mirror with the original through some thirty sensors (src/sdl/verify/, and the compares
# still inline in the engine's phases). A sensor that a change of the code detached — its call lost, its gate never
# open, its trace empty — makes no noise: the run ends clean because nothing looked. This test asks the judge two
# things.
#
#   1. How much it compared: the JUDGE-COUNTS line (verify/judge.cpp) of two clean runs — the title chain and a level
#      played by hand — against the counts held in tests/judge_counts.txt. The lockstep is deterministic: on the
#      reference DATA.DAT every number must be the held one (a compare lost in one phase of twelve is one twelfth
#      less of one number). On another archive (the SETUP audio words move the whole timeline) every sensor that has
#      a count there must have one.
#   2. Whether a difference found still ends a run: V2_JUDGE_FAULT flips one bit of the mirror's memory — of its DS
#      at a frame's begin or right after the mirror's sub_15546 in the post-VM chain, or of the strip bytes a sprite
#      is about to be painted from — and the run must end with the divergence exit (1) through the sensor that
#      watches that byte there: the phase snapshots (a watched word), the opcode trace's DS hash (any other byte,
#      also far past the first frames of a played level), the sound slot compare, the page-role invariant; after
#      sub_15546 the collision words' compare (an object's collision bits) and the whole-DS compare after the game
#      loop (any other byte), both at frame 3000 of the played level; the sprite stream compare at the played
#      level's 40000th sprite.
#
#   bash tests/judge_alive.sh                       needs ./vikings_headless (TEST=1 HEADLESS=1 RELEASE=1 make) and DATA.DAT
#   JUDGE_ALIVE=update bash tests/judge_alive.sh    rewrites tests/judge_counts.txt from this run (the reference archive only)
#
# The ten runs go in parallel (JOBS=k limits them).

cd "$(dirname "$0")/.."

if [ ! -x ./vikings_headless ]; then
    echo "FAIL: vikings_headless not built. Run: make clean && TEST=1 HEADLESS=1 RELEASE=1 make -j\$(nproc)"
    exit 2
fi
if [ ! -f DATA.DAT ]; then
    echo "FAIL: no DATA.DAT in $(pwd) — without the game's archive the judge has nothing to compare"
    exit 2
fi

export V2_FAST_VSYNC=${V2_FAST_VSYNC:-1}
JOBS=${JOBS:-$(nproc)}
HELD=tests/judge_counts.txt
WORK=$(mktemp -d "${TMPDIR:-/tmp}/vikings-judge-XXXXXXXX") || exit 2
trap 'rm -rf "$WORK"' EXIT

archive=$(python3 tests/reference_dat.py DATA.DAT "$WORK/DATA.DAT") || exit 2
if [ "$JUDGE_ALIVE" = update ] && [ "$archive" != exact ]; then
    echo "FAIL: JUDGE_ALIVE=update requires the unmodified reference DATA.DAT"
    exit 2
fi
[ "$archive" = exact ] || echo "DATA.DAT is not the reference archive ($archive): the counts are checked for presence, not number by number."

# name | replay | frames (0 = the replay's own budget) | V2_JUDGE_FAULT | the sensor that must end the run
RUNS="
title        | empty  | 200 |           |
level1       | level1 | 0   |           |
fault_psnap  | empty  | 200 | 100:0044  | PSNAP
fault_trace  | empty  | 200 | 100:0100  | trace
fault_audio  | empty  | 200 | 100:990E  | audio-sym
fault_pages  | empty  | 200 | 100:92F7  | gs-invariant
fault_deep   | level1 | 0   | 3000:0100 | trace
fault_coll   | level1 | 0   | 3000:13FB@15546 | collision
fault_loop   | level1 | 0   | 3000:0100@15546 | gameloop
fault_sprite | level1 | 0   | 40000:0000@strips | sprite-stream
"

run_one() {
    IFS='|' read -r name replay frames fault sensor <<< "$1"
    name=$(echo $name); replay=$(echo $replay); frames=$(echo $frames); fault=$(echo $fault)
    [ "$frames" != 0 ] || frames=$(cat "tests/replays/$replay.frames")
    V2_JUDGE_FAULT=$fault timeout -k 5 900 ./vikings_headless --replay-input="tests/replays/$replay.inp" \
        --max-frames="$frames" --dump-dir="$WORK/$name.dump" > "$WORK/$name.log" 2>&1
    echo $? > "$WORK/$name.rc"
}
export -f run_one
export WORK
grep '|' <<< "$RUNS" | xargs -P"$JOBS" -d '\n' -I{} bash -c 'run_one "$@"' _ {}

fail=0

# counts <name>: the run was clean and printed its JUDGE-COUNTS line -> $WORK/<name>.counts ("sensor=n" per line)
counts() {
    local name=$1 rc
    rc=$(cat "$WORK/$name.rc" 2>/dev/null)
    if [ "$rc" != 0 ]; then
        echo "FAIL $name: the run ended with ${rc:-no exit code} (a clean run was expected)"
        grep -a -E "HEADLESS DIVERGENCE|detail:" "$WORK/$name.log" | head -4 | sed 's/^/    /'
        return 1
    fi
    grep -a '^JUDGE-COUNTS:' "$WORK/$name.log" | tail -1 | sed 's/^JUDGE-COUNTS: *//' | tr ' ' '\n' | grep . > "$WORK/$name.counts"
    if [ ! -s "$WORK/$name.counts" ]; then
        echo "FAIL $name: the run printed no JUDGE-COUNTS line"
        return 1
    fi
}

# check <name>: the counts of the run against the held line of the same name
check() {
    local name=$1 bad=0 sensor want have n=0
    grep "^$name " "$HELD" 2>/dev/null | cut -d' ' -f2- | tr ' ' '\n' | grep . > "$WORK/$name.held"
    if [ ! -s "$WORK/$name.held" ]; then
        echo "FAIL $name: $HELD holds no counts of this run (JUDGE_ALIVE=update takes them)"
        return 1
    fi
    while IFS='=' read -r sensor want; do
        n=$((n + 1))
        have=$(grep "^$sensor=" "$WORK/$name.counts" | cut -d= -f2)
        if [ -z "$have" ]; then
            echo "FAIL $name: the judge prints no count of $sensor"; bad=1
        elif [ "$archive" = exact ] && [ "$have" != "$want" ]; then
            echo "FAIL $name: $sensor compared $have, held $want"; bad=1
        elif [ "$archive" != exact ] && [ "$want" != 0 ] && [ "$have" = 0 ]; then
            echo "FAIL $name: $sensor compared nothing ($want on the reference archive)"; bad=1
        fi
    done < "$WORK/$name.held"
    while IFS='=' read -r sensor have; do
        grep -q "^$sensor=" "$WORK/$name.held" || { echo "FAIL $name: $HELD holds no count of $sensor ($have in this run; JUDGE_ALIVE=update takes it)"; bad=1; }
    done < "$WORK/$name.counts"
    [ $bad = 0 ] || return 1
    if [ "$archive" = exact ]; then echo "PASS $name: $n sensors, every count as held"
    else echo "PASS $name: $n sensors, every sensor that counts on the reference archive counted"; fi
}

# fault <name> <n:addr> <sensor>: the planted difference ended the run, through that sensor
fault() {
    local name=$1 where=$2 sensor=$3 rc line got
    rc=$(cat "$WORK/$name.rc" 2>/dev/null)
    line=$(grep -a 'HEADLESS DIVERGENCE' "$WORK/$name.log" | head -1)
    got=$(sed -n 's/.*HEADLESS DIVERGENCE \[\([^ ]*\) .*/\1/p' <<< "$line")
    if ! grep -a -q '^JUDGE-FAULT:' "$WORK/$name.log"; then
        echo "FAIL $name: V2_JUDGE_FAULT=$where planted nothing (the run ended with ${rc:-no exit code})"
        return 1
    fi
    if [ "$rc" != 1 ] || [ -z "$got" ]; then
        echo "FAIL $name: the run with a difference planted at $where ended with ${rc:-no exit code}, no divergence (1) — the judge let it pass"
        return 1
    fi
    if [ "$archive" = exact ] && [ "$got" != "$sensor" ]; then
        echo "FAIL $name: the difference planted at $where was found by $got — $sensor watches that byte and saw nothing"
        return 1
    fi
    echo "PASS $name: the difference planted at $where ended the run — $(tr -d '=' <<< "$line" | sed 's/^ *//; s/ *$//')"
}

if [ "$JUDGE_ALIVE" = update ]; then
    counts title && counts level1 || { echo "judge_alive: nothing written"; exit 1; }
    {
        echo "# How much every sensor of the verification layer compares in the two clean runs of tests/judge_alive.sh on the"
        echo "# reference DATA.DAT: the JUDGE-COUNTS lines (src/sdl/verify/judge.h names the sensors)."
        echo "# JUDGE_ALIVE=update bash tests/judge_alive.sh rewrites the file."
        echo "title $(tr '\n' ' ' < "$WORK/title.counts" | sed 's/ $//')"
        echo "level1 $(tr '\n' ' ' < "$WORK/level1.counts" | sed 's/ $//')"
    } > "$HELD"
    echo "judge_alive: $HELD rewritten"
else
    counts title && check title || fail=1
    counts level1 && check level1 || fail=1
fi
while IFS='|' read -r name replay frames where sensor; do
    name=$(echo $name); where=$(echo $where); sensor=$(echo $sensor)
    [ -n "$where" ] || continue
    fault "$name" "$where" "$sensor" || fail=1
done <<< "$(grep '|' <<< "$RUNS")"

[ $fail = 0 ] && echo "judge_alive: all PASS" || echo "judge_alive: FAIL"
exit $fail
