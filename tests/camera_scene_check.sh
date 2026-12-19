#!/usr/bin/env bash
# tests/camera_scene_check.sh — the presenter's own camera (CAMERA SMOOTH, v2_smooth.cpp) leads and
# leashes in interactive play only. The engine has one notion of a scene: the mode word [3CC] = 8000h
# (word_288AC: the attract demo, the intro, a transition — the vikings walk on a recorded stream) or
# a scene slot (37..47, an LVX scene); the co-op gate (v2_coop_playing) and the wide view's gate
# (v2_scroll_limits_113b0) read it so. In a scene the camera is the script's: the presentation camera
# is the exact logical one, no approach, no leash. With the leash a scene's vikings stand up to 32 px
# off the screen positions the original shows them at.
#
# Two replays of the canon on the game binary under SDL's dummy drivers, with V2_CAMERA_TRACE=1 (one
# V2-CAMERA line per composition: the exact logical camera L, the target T, the presentation camera P):
#   attract  tests/replays/attract.inp — no input at all: the logos, the title and the attract chain's
#            demo levels (real levels below slot 37, played in mode 8000h). Nothing of it is
#            interactive, so P must equal L in every composition and the leash must never engage;
#            the run must have shown a demo level whose camera scrolled, or the check proves nothing.
#   play     tests/replays/level5.inp — a level played by hand (mode 0): the lead must be alive, a
#            target away from the logical camera in many compositions — the scene rule must not
#            switch the presentation camera off in play.
#
# Needs: the game build (BIN, default ./vikings — make), DATA.DAT beside it, python3.
#   bash tests/camera_scene_check.sh
set -u
export V2_CONTENT=0   # the canon content: never the content/ pack of the repo root (v2_main.cpp)
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${BIN:-vikings}
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$ROOT/DATA.DAT" ]; then echo "SKIP: no DATA.DAT beside $BIN"; exit 0; fi
D=$(mktemp -d /tmp/lv_camscene_XXXXXX)
fail=0

run_case() {   # run_case <name> <replay> <frame cap>: the replay on a stand of its own, the log there
    local R="$D/$1"
    mkdir -p "$R"
    ln -s "$ROOT/$BIN" "$R/vikings"; ln -s "$ROOT/ds_static.bin" "$R/ds_static.bin"; ln -s "$ROOT/exe_static.bin" "$R/exe_static.bin"
    ln -s "$ROOT/vikings_keymap.cfg" "$R/vikings_keymap.cfg"; ln -s "$ROOT/DATA.DAT" "$R/DATA.DAT"
    # the options under test, whatever the defaults become: the sub-pixel layers (the camera lives in
    # their composition) and the presenter's camera
    printf '# options\nsubpixel=1\ncamera=1\n' > "$R/v2_options.cfg"
    # V2_VIEW_W=320: the canon's replays are recordings at 320 px (tests/wide_canon.sh)
    ( cd "$R" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_VIEW_W=320 V2_CAMERA_TRACE=1 \
        timeout -k 5 300 ./vikings --replay-input="$ROOT/$2" --max-frames="$3" > run.log 2>&1; echo $? > rc.txt )
}

check_case() {   # check_case <name> <scene|play>
    local name=$1 R="$D/$1" rc verdict
    rc=$(cat "$R/rc.txt")
    verdict=$(python3 -I - "$R/run.log" "$2" <<'EOF'
import re, sys
log, kind = sys.argv[1], sys.argv[2]
cam = re.compile(rb'^V2-CAMERA f(\d+) r\d+ g(\d+) t=[\d.]+ V=-?\d+,-?\d+ L=(-?[\d.]+),(-?[\d.]+) T=(-?[\d.]+),(-?[\d.]+) P=(-?[\d.]+),(-?[\d.]+) leash=(\d+)')
lvl = re.compile(rb'level init complete for level (\d+)')
lines = []; levels = []
for raw in open(log, 'rb'):
    m = cam.match(raw)
    if m:
        f, g = int(m.group(1)), int(m.group(2))
        L = (float(m.group(3)), float(m.group(4))); T = (float(m.group(5)), float(m.group(6))); P = (float(m.group(7)), float(m.group(8)))
        lines.append((f, g, L, T, P, int(m.group(9))))
        continue
    m = lvl.search(raw)
    if m: levels.append(int(m.group(1)))
EPS = 0.0015                      # the trace prints three decimals
off  = [r for r in lines if abs(r[4][0] - r[2][0]) > EPS or abs(r[4][1] - r[2][1]) > EPS or r[5]]
led  = [r for r in lines if abs(r[3][0] - r[2][0]) > EPS or abs(r[3][1] - r[2][1]) > EPS]
span = {}
for f, g, L, T, P, leash in lines:
    lo, hi = span.get(g, (L[0], L[0])); span[g] = (min(lo, L[0]), max(hi, L[0]))
scrolled = max((hi - lo for lo, hi in span.values()), default=0.0)
if kind == 'scene':
    if not any(l < 37 for l in levels):
        print(f"VOID no demo level (a slot below 37) was loaded: levels {levels}")
    elif len(lines) < 50 or scrolled < 32.0:
        print(f"VOID the trace shows no scrolling world: {len(lines)} compositions, the logical camera moved {scrolled:.0f} px")
    elif off:
        worst = max(off, key=lambda r: abs(r[4][0] - r[2][0]) + abs(r[4][1] - r[2][1]))
        print(f"BAD {len(off)} of {len(lines)} compositions with the presentation camera off the logical one "
              f"(the worst at frame {worst[0]}: L={worst[2][0]:.3f},{worst[2][1]:.3f} P={worst[4][0]:.3f},{worst[4][1]:.3f}, leash {worst[5]})")
    else:
        print(f"OK {len(lines)} compositions, the logical camera moved {scrolled:.0f} px, P = L in all")
else:
    if len(led) < 50:
        print(f"BAD the lead is dead in play: {len(led)} of {len(lines)} compositions with a target off the logical camera")
    else:
        print(f"OK {len(led)} of {len(lines)} compositions lead the camera")
EOF
)
    if [ "$rc" -ne 0 ]; then echo "FAIL $name: exit $rc (see $R/run.log)"; fail=1; return; fi
    case "$verdict" in
        OK*)  echo "PASS $name: ${verdict#OK }" ;;
        *)    echo "FAIL $name: ${verdict#* } (see $R/run.log)"; fail=1 ;;
    esac
}

run_case attract tests/replays/attract.inp 2700 & run_case play tests/replays/level5.inp 3139 & wait
check_case attract scene
check_case play play
if [ "$fail" -eq 0 ]; then rm -rf "$D"; fi
exit "$fail"
