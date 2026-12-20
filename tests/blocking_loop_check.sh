#!/usr/bin/env bash
# tests/blocking_loop_check.sh — a menu left alone waits.
#
# The original's blocking loops turn until something answers and count nothing: the inventory (sub_11ba5, loc_11c1f
# .. 1C4C jnb loc_11C1F — until sub_11cbb answers with the carry) and the level's Yes/No prompt (sub_1041c ->
# sub_104a1, loc_104c3 .. 04EE jmp loc_104c3 — until sub_105cb does). The game build's mirrors of the two counted
# 10000 turns and then went on as if they had been answered: an inventory left open closed itself after 143
# seconds and the game ran on under it, a prompt answered itself.
#
# Two scenes on the game build under SDL's dummy drivers, each on the first level (the level1 replay's way there,
# the opening box dismissed): TAB at frame 3800 opens the inventory, ESC at frame 3800 opens the prompt; nothing
# is pressed after that. V2_DRAIN_LOG prints every turn of a blocking loop with the loop's name: the loop must
# still be turning 10400 frames later, when the run's frame budget ends it — the run ends by itself, status 0.
#
# Needs: a game build (BIN, default ./vikings — make), DATA.DAT.
#   bash tests/blocking_loop_check.sh
set -u
export V2_CONTENT=0
BIN=${BIN:-vikings}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$ROOT/DATA.DAT" ]; then echo "SKIP: no DATA.DAT in $ROOT"; exit 0; fi
D=$(mktemp -d /tmp/lv_block_XXXXXX)
ln -s "$ROOT/$BIN" "$D/vikings"
for f in ds_static.bin exe_static.bin vikings_keymap.cfg DATA.DAT; do ln -s "$ROOT/$f" "$D/$f"; done
printf '# options\n' > "$D/v2_options.cfg"
# the way into the first level and past its opening box: the synthetic inventory scenario up to its second SPACE
awk '$1 ~ /^#/ || $1 <= 3680' "$ROOT/tests/replays/synth_pause_item.inp" > "$D/head.inp"
OPEN=3800; LAST=14200      # the key's frame; the run's last frame: 10400 turns after the loop's first
fail=0
scene() {   # scene <name> <key> <the loop's name in the log>
    cp "$D/head.inp" "$D/$1.inp"
    printf '%d KD %s\n%d KU %s\n' "$OPEN" "$2" "$((OPEN + 40))" "$2" >> "$D/$1.inp"
    ( cd "$D" && env V2_DRAIN_LOG=1 SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_VIEW_W=320 \
        timeout -k 5 900 ./vikings --replay-input="$1.inp" --max-frames="$LAST" > "$D/run_$1.log" 2>&1 )
    local rc=$? first last n
    if [ $rc != 0 ]; then echo "FAIL: $1 — the run ended with $rc (see $D/run_$1.log)"; fail=1; return; fi
    first=$(grep -a "^LOOPTICK f=[0-9]* $3\$" "$D/run_$1.log" | head -1 | sed 's/^LOOPTICK f=\([0-9]*\) .*/\1/')
    last=$(grep -a "^LOOPTICK f=[0-9]* $3\$" "$D/run_$1.log" | tail -1 | sed 's/^LOOPTICK f=\([0-9]*\) .*/\1/')
    n=$(grep -a -c "^LOOPTICK f=[0-9]* $3\$" "$D/run_$1.log")
    if [ -z "$first" ]; then echo "FAIL: $1 — the loop '$3' never turned: the scene did not open it (see $D/run_$1.log)"; fail=1; return; fi
    if [ "$last" != "$LAST" ]; then
        echo "FAIL: $1 — the loop '$3' turned $n times, frames $first..$last, and ended by itself: at frame $LAST, the run's last, the game was past it (see $D/run_$1.log)"
        fail=1; return
    fi
    echo "PASS: $1 — the loop '$3' turned $n times, frames $first..$last: still waiting when the run's budget ended it"
}
scene inventory TAB pause
scene prompt ESC pw_body
if [ $fail = 0 ]; then rm -rf "$D"; echo "blocking_loop_check: all PASS"; else echo "blocking_loop_check: FAIL (stand kept: $D)"; fi
exit $fail
