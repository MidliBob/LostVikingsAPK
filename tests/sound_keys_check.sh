#!/usr/bin/env bash
# tests/sound_keys_check.sh — the original's sound hotkeys work in the game.
#
# ALT+S switches the sound effects off and on, ALT+M the music (sub_108c8: XOR byte ptr word_287E4, 1 and
# XOR byte ptr word_287E2, 1 — the low bytes of ds:0304h and ds:0302h). The game build's mirror made the XOR
# through a reference into the DS image, behind the typed state carrier: the carrier's member kept the old value,
# and the frame's check of the carrier against the image ended the game — "FATAL: stage-4 evac desync", status 1 —
# at the first frame after either key.
#
# Two scenes on the game build under SDL's dummy drivers, each on the first level (the level1 replay's way there,
# the opening box dismissed): ALT is held from frame 3800, S or M is tapped for one frame at 3810. The run must
# reach its last frame (status 0), and the end state (V2_GOLDEN_DUMP) must carry the tapped key's mute word as 1
# and the other one as 0.
#
# Needs: a game build (BIN, default ./vikings — make), DATA.DAT.
#   bash tests/sound_keys_check.sh
set -u
export V2_CONTENT=0
BIN=${BIN:-vikings}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$ROOT/DATA.DAT" ]; then echo "SKIP: no DATA.DAT in $ROOT"; exit 0; fi
D=$(mktemp -d /tmp/lv_sndkeys_XXXXXX)
ln -s "$ROOT/$BIN" "$D/vikings"
for f in ds_static.bin exe_static.bin vikings_keymap.cfg DATA.DAT; do ln -s "$ROOT/$f" "$D/$f"; done
printf '# options\n' > "$D/v2_options.cfg"
# the way into the first level and past its opening box: the synthetic inventory scenario up to its second SPACE
awk '$1 ~ /^#/ || $1 <= 3680' "$ROOT/tests/replays/synth_pause_item.inp" > "$D/head.inp"
LAST=4400
fail=0
word() { grep -a "^$1 " "$2" | sed 's/.*= *//'; }   # the named word of a state dump
scene() {   # scene <name> <key> <the word the key toggles> <the other word>
    cp "$D/head.inp" "$D/$1.inp"
    printf '3800 KD LALT\n3810 KD %s\n3811 KU %s\n3830 KU LALT\n' "$2" "$2" >> "$D/$1.inp"
    ( cd "$D" && env V2_GOLDEN_DUMP="$D/end_$1.txt" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_VIEW_W=320 \
        timeout -k 5 300 ./vikings --replay-input="$1.inp" --max-frames="$LAST" > "$D/run_$1.log" 2>&1 )
    local rc=$? on off
    if [ $rc != 0 ]; then
        echo "FAIL: $1 — the run ended with $rc: $(grep -a 'FATAL' "$D/run_$1.log" | head -1) (see $D/run_$1.log)"
        fail=1; return
    fi
    if [ ! -s "$D/end_$1.txt" ]; then echo "FAIL: $1 — the run left no end state (see $D/run_$1.log)"; fail=1; return; fi
    on=$(word "$3" "$D/end_$1.txt"); off=$(word "$4" "$D/end_$1.txt")
    if [ "$on" != 0001 ] || [ "$off" != 0000 ]; then
        echo "FAIL: $1 — after ALT+$2 the end state has $3 = $on (expected 0001) and $4 = $off (expected 0000)"
        fail=1; return
    fi
    echo "PASS: $1 — ALT+$2: the run reached frame $LAST, $3 = $on, $4 = $off"
}
scene effects S sfx_mute music_mute
scene music M music_mute sfx_mute
if [ $fail = 0 ]; then rm -rf "$D"; echo "sound_keys_check: all PASS"; else echo "sound_keys_check: FAIL (stand kept: $D)"; fi
exit $fail
