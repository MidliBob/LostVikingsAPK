#!/usr/bin/env bash
# tests/snes_sfx_map_check.sh — tools/assets/snes_sfx_map.json is what its tool gives.
#
# The PC -> SNES effect map the content pack carries (chunk 0x317) is derived by tools/assets/snes_sfx_map.py
# from the two games' scripts and one measured input: the lengths the anim VM's commands consume over the canon
# replays (the V2_ANIM_DUMP corpus). The tool took that corpus, and a hint file, from fixed places under /tmp
# that nothing in the repository makes — the tracked map could not be derived again. The inputs are named now
# (--anim-dump, --class-banks), and this check does the whole derivation: the corpus with the game build —
# every replay of tests/replays under SDL's dummy drivers — and the tool with --check: what it derives must be
# the tracked map, entry for entry.
#
# Needs: the game build (BIN, default ./vikings — make), DATA.DAT, python3; the SNES DE ROM
# (roms/LostVikingsDE.sfc or LV_SNES_ROM) and the unpacked archive (assets_raw/chunks/dec) — skipped without
# these two.
#   bash tests/snes_sfx_map_check.sh
#   JOBS=4 bash tests/snes_sfx_map_check.sh
set -u
export V2_CONTENT=0   # the canon's content: the replays are the canon's
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${BIN:-vikings}
JOBS=${JOBS:-$(nproc)}
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
ROM=${LV_SNES_ROM:-$ROOT/roms/LostVikingsDE.sfc}
if [ ! -f "$ROM" ]; then echo "SKIP: no SNES DE ROM at $ROM (LV_SNES_ROM)"; exit 0; fi
if [ ! -f "$ROOT/assets_raw/chunks/dec/0449.bin" ]; then echo "SKIP: no unpacked archive at $ROOT/assets_raw/chunks/dec"; exit 0; fi
D=$(mktemp -d /tmp/lv_sfxmap_XXXXXX)
mkdir -p "$D/dump" "$D/run"
ln -s "$ROOT/$BIN" "$D/run/vikings"
for f in ds_static.bin exe_static.bin vikings_keymap.cfg DATA.DAT; do ln -s "$ROOT/$f" "$D/run/$f"; done
printf '# options\n' > "$D/run/v2_options.cfg"
export ROOT D
one() {
    local inp=$1 name frames
    name=$(basename "$inp" .inp); frames=6000
    [ -f "$ROOT/tests/replays/$name.frames" ] && frames=$(cat "$ROOT/tests/replays/$name.frames")
    ( cd "$D/run" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_AIL_FRAME_TICKS=1 \
        V2_ANIM_DUMP="$D/dump/$name.txt" timeout -k 5 900 ./vikings --replay-input="$inp" --max-frames="$frames" > /dev/null 2>&1 )
    echo "$name $?"
}
export -f one
ls "$ROOT"/tests/replays/*.inp | xargs -P "$JOBS" -I{} bash -c 'one {}' > "$D/runs.txt"
bad=$(awk '$2 != 0' "$D/runs.txt" | tr '\n' ' ')
if [ -n "$bad" ]; then echo "FAIL: a replay did not end by itself: $bad(stand kept: $D)"; exit 1; fi
rows=$(cat "$D"/dump/*.txt 2>/dev/null | wc -l)
if [ "$rows" -lt 1000 ]; then echo "FAIL: the corpus has $rows rows — V2_ANIM_DUMP wrote next to nothing (stand kept: $D)"; exit 1; fi
( cd "$ROOT" && LV_SNES_ROM="$ROM" python3 tools/assets/snes_sfx_map.py --anim-dump "$D/dump/*.txt" --check ) > "$D/tool.log" 2>&1
rc=$?
if [ $rc -ne 0 ]; then
    grep -a '^DIFF\|DIFFERS\|Error\|error' "$D/tool.log" | cut -c1-300 | head -12
    echo "FAIL: tools/assets/snes_sfx_map.json is not what tools/assets/snes_sfx_map.py derives from $(wc -l < "$D/runs.txt") replays' corpus ($rows rows) — exit $rc (see $D/tool.log)"
    exit 1
fi
echo "PASS: $(tail -1 "$D/tool.log") — derived from the corpus of $(wc -l < "$D/runs.txt") replays ($rows rows)"
rm -rf "$D"
exit 0
