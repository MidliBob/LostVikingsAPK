#!/usr/bin/env bash
# tests/sound_keys_check.sh — the original's sound hotkeys work in the game.
#
# ALT+S switches the sound effects off and on, ALT+M the music (sub_108c8: XOR byte ptr word_287E4, 1 and
# XOR byte ptr word_287E2, 1 — the low bytes of ds:0304h and ds:0302h). The game build's mirror made the XOR
# through a reference into the DS image, behind the typed state carrier: the carrier's member kept the old value,
# and the frame's check of the carrier against the image ended the game — "FATAL: stage-4 evac desync", status 1 —
# at the first frame after either key.
#
# The game clears the key's byte after it has switched (MOV byte_3166B, 0 / MOV byte_3167E, 0), and the keyboard
# interrupt sets it again only at the key's next make code — the press, or a typematic repeat while it is held.
# The port's keyboard filled the byte from the key's state before every read, the game's clear notwithstanding:
# with ALT down, a held S or M switched the sound at every frame.
#
# The scenes, on the game build under SDL's dummy drivers, each on the first level (the level1 replay's way
# there, the opening box dismissed), ALT held from frame 3800 unless the scene says otherwise. The run must reach
# its last frame (status 0), and the end state (V2_GOLDEN_DUMP) must carry the two mute words the scene names:
#   effects  S tapped for one frame at 3810                       -> the effects off, the music on
#   music    M tapped for one frame at 3810                       -> the music off, the effects on
#   held     S down at 3810, up at 3850                           -> the effects off: one press, one switch
#   repeat   S down at 3810, two typematic repeats, up at 3850    -> three switches: the effects off
#   pending  S down at 3790 and held; ALT down for 3810..3811     -> one switch when ALT comes: the effects off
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
scene() {   # scene <name> <the key events after the way in> <sfx_mute expected> <music_mute expected> <what the keys were>
    cp "$D/head.inp" "$D/$1.inp"
    printf "$2" >> "$D/$1.inp"
    ( cd "$D" && env V2_GOLDEN_DUMP="$D/end_$1.txt" SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_VIEW_W=320 \
        timeout -k 5 300 ./vikings --replay-input="$1.inp" --max-frames="$LAST" > "$D/run_$1.log" 2>&1 )
    local rc=$? sfx music
    if [ $rc != 0 ]; then
        echo "FAIL: $1 — the run ended with $rc: $(grep -a 'FATAL' "$D/run_$1.log" | head -1) (see $D/run_$1.log)"
        fail=1; return
    fi
    if [ ! -s "$D/end_$1.txt" ]; then echo "FAIL: $1 — the run left no end state (see $D/run_$1.log)"; fail=1; return; fi
    sfx=$(word sfx_mute "$D/end_$1.txt"); music=$(word music_mute "$D/end_$1.txt")
    if [ "$sfx" != "$3" ] || [ "$music" != "$4" ]; then
        echo "FAIL: $1 — $5: the end state has sfx_mute = $sfx (expected $3) and music_mute = $music (expected $4)"
        fail=1; return
    fi
    echo "PASS: $1 — $5: the run reached frame $LAST, sfx_mute = $sfx, music_mute = $music"
}
scene effects '3800 KD LALT\n3810 KD S\n3811 KU S\n3830 KU LALT\n' 0001 0000 'ALT+S, a tap'
scene music   '3800 KD LALT\n3810 KD M\n3811 KU M\n3830 KU LALT\n' 0000 0001 'ALT+M, a tap'
scene held    '3800 KD LALT\n3810 KD S\n3850 KU S\n3860 KU LALT\n' 0001 0000 'ALT+S held for 40 frames'
scene repeat  '3800 KD LALT\n3810 KD S\n3825 KR S\n3840 KR S\n3850 KU S\n3860 KU LALT\n' 0001 0000 'ALT+S held, two typematic repeats'
scene pending '3790 KD S\n3810 KD LALT\n3812 KU LALT\n3850 KU S\n' 0001 0000 'S held, then ALT for two frames'
if [ $fail = 0 ]; then rm -rf "$D"; echo "sound_keys_check: all PASS"; else echo "sound_keys_check: FAIL (stand kept: $D)"; fi
exit $fail
