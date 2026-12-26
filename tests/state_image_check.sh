#!/usr/bin/env bash
# tests/state_image_check.sh — a state image is a function of the world, and the whole of it.
#
# The image (src/sdl/app/state_image.cpp: the debug SAVE's file, the image the lockstep sends to a joining client,
# the rewind ring's slots) carries the pages' sprite records as they lie in memory — the PGLS block, 96 bytes a
# record (src/sdl/v2_render_funcs.h, V2DrawCmd). Three of those bytes belonged to no field: the layout's gaps at
# +19, +30 and +31 held whatever the stack held when the record was filled, and two images of one world differed
# there.
#
# And a process that starts from an image goes on exactly as the process that saved it. The image did not carry
# everything the port keeps beside the DS — the HUD band's pixels, painted only where something changes; the
# level's parallax layer, loaded again by every way of restoring a world but one — and a game started from a saved
# state (V2_LOAD_STATE) showed a black HUD band and an empty parallax window.
#
# The scenes, on the game build under SDL's dummy drivers, the sound driver ticked by the frames (the world is then
# a function of its input):
#   twice    — a canon replay (REPLAY, default level1) to its last frame, the state saved at the run's end
#              (V2_SAVE_STATE), twice: every record of the PGLS block holds zero at +19, +30 and +31 — the fields
#              that stand where the gaps were — and the two runs' images are the same bytes
#   fresh    — the first level, its opening box dismissed, no key held (the synthetic inventory scenario's way in):
#              the debug SAVE asked for at a UI tick (V2_UI_TESTSAVE), then a fresh process from that state
#              (V2_LOAD_STATE). The fresh process's first two frames must be the saver's two frames after the
#              save: the same DS at every flip (V2_DSHASH) and the same pixels (V2_FLIP_DUMP)
#   content  — the same for the content pack's first level, which has a parallax layer; skipped without a
#              content pack
#
# And the image is the game's world alone. The sound a player hears is not part of it: the SNES sound world
# (src/sdl/v2_snes_sound.cpp) read its driver and its data through the game's chunk reader, whose stream and ring
# went into the game's FS segment — the level's tile map — and the pages' records followed from it.
#   sound    — the content pack's first level for 400 frames with the PC's sound and again with the SNES sound
#              world: the two images are the same bytes in every block but the PC sound driver's own (its
#              memory, its timbre cache, the chip's registers); skipped without a content pack
#
# Needs: a game build (BIN, default ./vikings — make), DATA.DAT, python3; content/ for the content and sound scenes.
#   bash tests/state_image_check.sh
#   REPLAY=level2 bash tests/state_image_check.sh
#   SCENES=fresh bash tests/state_image_check.sh
set -u
export V2_CONTENT=0   # the canon's content unless a scene names the pack: the replays are the canon's
BIN=${BIN:-vikings}
REPLAY=${REPLAY:-level1}
SCENES=${SCENES:-twice fresh content sound}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
CONTENT=${CONTENT:-$ROOT/content}
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$ROOT/DATA.DAT" ]; then echo "SKIP: no DATA.DAT in $ROOT"; exit 0; fi
D=$(mktemp -d /tmp/lv_stimg_XXXXXX)
ln -s "$ROOT/$BIN" "$D/vikings"
for f in ds_static.bin exe_static.bin vikings_keymap.cfg DATA.DAT; do ln -s "$ROOT/$f" "$D/$f"; done
printf '# options\n' > "$D/v2_options.cfg"
RUN="SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_AIL_FRAME_TICKS=1"
fail=0

twice() {
    local inp="$ROOT/tests/replays/$REPLAY.inp" frames=6000 k rc
    if [ ! -f "$inp" ]; then echo "FAIL: twice — no replay $inp"; fail=1; return; fi
    [ -f "$ROOT/tests/replays/$REPLAY.frames" ] && frames=$(cat "$ROOT/tests/replays/$REPLAY.frames")
    for k in a b; do
        ( cd "$D" && env $RUN V2_VIEW_W=320 V2_SAVE_STATE="$D/$k.v2s" timeout -k 5 600 ./vikings --replay-input="$inp" --max-frames="$frames" > "$D/run_$k.log" 2>&1 )
        rc=$?
        [ $rc = 0 ] || { echo "FAIL: twice — run $k ended with $rc (see $D/run_$k.log)"; fail=1; return; }
        [ -s "$D/$k.v2s" ] || { echo "FAIL: twice — run $k saved no state (see $D/run_$k.log)"; fail=1; return; }
    done
    python3 - "$D/a.v2s" "$D/b.v2s" <<'PYEOF' || fail=1
import struct, sys
REC = 96
def blocks(path):
    d = open(path, "rb").read()
    assert d[:4] == b"V2S1", "%s: not a state image" % path
    n = struct.unpack_from("<I", d, 4)[0]; off = 8; out = {}
    for _ in range(n):
        tag = d[off:off + 4]; ln = struct.unpack_from("<I", d, off + 4)[0]; off += 8
        out[tag] = d[off:off + ln]; off += ln
    assert off == len(d), "%s: %d bytes behind the last block" % (path, len(d) - off)
    return d, out
def records(pgls):
    off = 4; recs = []
    for page in range(3):
        n, used = struct.unpack_from("<II", pgls, off); off += 8
        for i in range(n): recs.append((page, i, pgls[off + i * REC: off + (i + 1) * REC]))
        off += n * REC + used
    assert off == len(pgls), "the PGLS block does not end at its last page"
    return recs
bad = 0
a, ablk = blocks(sys.argv[1]); b, bblk = blocks(sys.argv[2])
if b"PGLS" not in ablk:
    print("FAIL: twice — the image has no PGLS block"); sys.exit(1)
recs = records(ablk[b"PGLS"])
if not recs:
    print("FAIL: twice — the pages hold no record at the run's end: nothing was checked"); sys.exit(1)
dirty = [(p, i, r[19], r[30], r[31]) for p, i, r in recs if r[19] or r[30] or r[31]]
if dirty:
    bad = 1
    print("FAIL: twice — %d of %d page records hold something where no field stands (+19, +30, +31):" % (len(dirty), len(recs)))
    for p, i, x, y, z in dirty[:8]: print("  page %d record %d: %02X / %02X %02X" % (p, i, x, y, z))
if a != b:
    bad = 1
    diff = [t.decode() for t in ablk if ablk[t] != bblk.get(t)]
    print("FAIL: twice — two runs of one replay gave two images (%d and %d bytes); the blocks that differ: %s" % (len(a), len(b), ", ".join(diff) or "none — the order or the count"))
if not bad:
    print("PASS: twice — %d page records without a stray byte, two runs — one image (%d bytes)" % (len(recs), len(a)))
sys.exit(bad)
PYEOF
}

# fresh_scene <name> <UI tick of the save> <last frame of the saver's first run> <environment> <the saver's own environment> <the saver's arguments>
fresh_scene() {
    local name=$1 tick=$2 last=$3 envs=$4 saver=$5 args=$6 n F rc
    mkdir -p "$D/$name/A" "$D/$name/B"; rm -f "$D/v2_save_1.state"
    # the saver, once to learn the game frame the UI tick falls on (the ticks do not count a level's load)
    ( cd "$D" && env $RUN $envs $saver V2_DSHASH=1 V2_UI_TESTSAVE="$tick:1" timeout -k 5 600 ./vikings --debug $args --max-frames="$last" > "$D/$name/a0.log" 2>&1 )
    n=$(grep -a -n 'V2-STATE: saved' "$D/$name/a0.log" | head -1 | cut -d: -f1)
    if [ -z "$n" ]; then echo "FAIL: $name — the state was not saved by frame $last (see $D/$name/a0.log)"; fail=1; return; fi
    F=$(sed -n "$((n + 1)),\$p" "$D/$name/a0.log" | grep -a -m1 '^V2-DSHASH f' | sed -E 's/^V2-DSHASH f([0-9]+) .*/\1/')
    if [ -z "$F" ]; then echo "FAIL: $name — no frame after the save (see $D/$name/a0.log)"; fail=1; return; fi
    # ... and again, with the flips of the two frames after the save
    rm -f "$D/v2_save_1.state"
    ( cd "$D" && env $RUN $envs $saver V2_DSHASH=1 V2_UI_TESTSAVE="$tick:1" V2_FLIP_DUMP="$D/$name/A:$F-$((F + 1))" timeout -k 5 600 ./vikings --debug $args --max-frames="$((F + 3))" > "$D/$name/a.log" 2>&1 )
    rc=$?; [ $rc = 0 ] || { echo "FAIL: $name — the saver ended with $rc (see $D/$name/a.log)"; fail=1; return; }
    # the fresh process: no replay, the state at its start
    ( cd "$D" && env $RUN $envs V2_DSHASH=1 V2_LOAD_STATE=v2_save_1.state V2_FLIP_DUMP="$D/$name/B:1-2" timeout -k 5 600 ./vikings --debug --max-frames=4 > "$D/$name/b.log" 2>&1 )
    rc=$?; [ $rc = 0 ] || { echo "FAIL: $name — the fresh process ended with $rc (see $D/$name/b.log)"; fail=1; return; }
    python3 - "$name" "$F" "$D/$name" <<'PYEOF' || fail=1
import glob, os, re, sys
name, F, d = sys.argv[1], int(sys.argv[2]), sys.argv[3]
def hashes(log, frame):
    text = open(log, "rb").read().decode("latin-1")
    return [m.group(1) for m in re.finditer(r"(?m)^V2-DSHASH f%d n=\d+ ([0-9A-F]+)" % frame, text)]
def read_ppm(p):
    b = open(p, "rb").read(); parts = []; i = 0
    while len(parts) < 4:
        while b[i:i + 1].isspace(): i += 1
        j = i
        while not b[j:j + 1].isspace(): j += 1
        parts.append(b[i:j]); i = j
    w, h = int(parts[1]), int(parts[2]); i += 1
    return w, h, b[i:i + w * h * 3]
bad = 0; flips = 0
for k in (0, 1):
    ha, hb = hashes(os.path.join(d, "a.log"), F + k), hashes(os.path.join(d, "b.log"), 1 + k)
    if not ha or ha != hb:
        bad = 1
        print("FAIL: %s — the DS of frame %d after the save: the saver %s, the fresh process %s" % (name, k + 1, " ".join(ha) or "-", " ".join(hb) or "-"))
    A = sorted(glob.glob(os.path.join(d, "A", "flip_*_f%d.ppm" % (F + k))))
    B = sorted(glob.glob(os.path.join(d, "B", "flip_*_f%d.ppm" % (1 + k))))
    if not A or len(A) != len(B):
        bad = 1
        print("FAIL: %s — frame %d after the save: %d flips of the saver, %d of the fresh process" % (name, k + 1, len(A), len(B)))
        continue
    for a, b in zip(A, B):
        wa, ha_, pa = read_ppm(a); wb, hb_, pb = read_ppm(b); flips += 1
        if (wa, ha_) != (wb, hb_):
            bad = 1
            print("FAIL: %s — %s is %dx%d, %s %dx%d" % (name, os.path.basename(a), wa, ha_, os.path.basename(b), wb, hb_))
            continue
        differ = [(i // 3) // wa for i in range(0, len(pa), 3) if pa[i:i + 3] != pb[i:i + 3]]
        if differ:
            bad = 1
            print("FAIL: %s — %s against %s: %d pixels differ, rows %d..%d" % (name, os.path.basename(a), os.path.basename(b), len(differ), min(differ), max(differ)))
            break
if not bad:
    print("PASS: %s — a fresh process from the state saved before frame %d: its first two frames are the saver's (%d flips, the DS at every one)" % (name, F, flips))
sys.exit(bad)
PYEOF
}

# the pack's first level under each sound world: one image of the game
sound_scene() {
    local snd rc
    printf '100 KD SPACE\n102 KU SPACE\n160 KD SPACE\n162 KU SPACE\n220 KD SPACE\n222 KU SPACE\n' > "$D/sbox.inp"   # the level's opening box away
    for snd in 0 1; do
        printf '# options\nsound=%s\n' "$snd" > "$D/v2_options.cfg"
        ( cd "$D" && env $RUN V2_VIEW_W=320 V2_ASSETS_DIR="$CONTENT/.compiled" V2_EXE_STATIC="$CONTENT/exe_static.bin" V2_START_LEVEL=0 \
            V2_SAVE_STATE="$D/snd$snd.v2s" timeout -k 5 600 ./vikings --replay-input=sbox.inp --max-frames=400 > "$D/snd_$snd.log" 2>&1 )
        rc=$?
        printf '# options\n' > "$D/v2_options.cfg"
        [ $rc = 0 ] || { echo "FAIL: sound — the run with sound=$snd ended with $rc (see $D/snd_$snd.log)"; fail=1; return; }
        [ -s "$D/snd$snd.v2s" ] || { echo "FAIL: sound — the run with sound=$snd saved no state (see $D/snd_$snd.log)"; fail=1; return; }
    done
    if ! grep -a -q 'V2-SNESSND: driver' "$D/snd_1.log"; then echo "FAIL: sound — the SNES sound world did not start (see $D/snd_1.log)"; fail=1; return; fi
    python3 - "$D/snd0.v2s" "$D/snd1.v2s" <<'PYEOF' || fail=1
import struct, sys
DRIVER = (b"AILN", b"AILC", b"OPLR")          # the PC sound driver's own world
def blocks(path):
    d = open(path, "rb").read()
    assert d[:4] == b"V2S1", "%s: not a state image" % path
    n = struct.unpack_from("<I", d, 4)[0]; off = 8; out = {}
    for _ in range(n):
        tag = d[off:off + 4]; ln = struct.unpack_from("<I", d, off + 4)[0]; off += 8
        out[tag] = d[off:off + ln]; off += ln
    return out
a, b = blocks(sys.argv[1]), blocks(sys.argv[2])
bad = 0
for t in a:
    if t in DRIVER or a[t] == b.get(t): continue
    x, y = a[t], b.get(t, b"")
    at = [i for i in range(min(len(x), len(y))) if x[i] != y[i]]
    bad = 1
    print("FAIL: sound — block %s of the game's image depends on the sound world: %d bytes differ (+%X..+%X)" % (
        t.decode(), len(at), at[0] if at else 0, at[-1] if at else 0))
if not bad:
    print("PASS: sound — the PC's sound and the SNES sound world: one image of the game (%d blocks)" % len(a))
sys.exit(bad)
PYEOF
}

for scene in $SCENES; do
    case "$scene" in
    twice) twice ;;
    fresh)
        # the way into the first level and past its opening box: the synthetic inventory scenario up to its second SPACE
        awk '$1 ~ /^#/ || $1 <= 3680' "$ROOT/tests/replays/synth_pause_item.inp" > "$D/head.inp"
        fresh_scene fresh 3650 3900 "V2_VIEW_W=320" "" "--replay-input=head.inp"
        ;;
    content)
        if [ ! -f "$CONTENT/.compiled/0768.bin" ]; then echo "SKIP: content — no content pack at $CONTENT (make content)"; continue; fi
        # the saver goes straight to the pack's first level (V2_START_LEVEL: a level with a HUD and a parallax layer,
        # its opening box up, nothing pressed); the fresh process starts where a game starts — at the title — and
        # takes the state there
        printf '300 KD SPACE\n302 KU SPACE\n340 KD SPACE\n342 KU SPACE\n380 KD SPACE\n382 KU SPACE\n' > "$D/box.inp"   # the level's opening box away
        fresh_scene content 300 900 "V2_ASSETS_DIR=$CONTENT/.compiled V2_EXE_STATIC=$CONTENT/exe_static.bin" "V2_START_LEVEL=0" "--replay-input=box.inp"
        ;;
    sound)
        if [ ! -f "$CONTENT/.compiled/0768.bin" ]; then echo "SKIP: sound — no content pack at $CONTENT (make content)"; continue; fi
        sound_scene
        ;;
    *) echo "FAIL: unknown scene $scene"; fail=1 ;;
    esac
done
if [ $fail = 0 ]; then rm -rf "$D"; echo "state_image_check: all PASS"; else echo "state_image_check: FAIL (stand kept: $D)"; fi
exit $fail
