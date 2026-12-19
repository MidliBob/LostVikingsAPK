#!/usr/bin/env bash
# tests/obj_trace_check.sh — the per-object trace of the world scripts. V2_TRACE_OBJECT=<hex slot>
# prints one V2-OBJ-TRACE line per instruction that object executes (the executors' G_POST,
# engine/vm_gen.h, and the interpreter loop of engine/vm_core.cpp): the opcode, the pc before and after it, the
# accumulator before and after it and the object's code segment. It is a debugging instrument: what
# it prints has to be what the VM held.
#
# The check needs no knowledge of a script: opcode 03 is the jump — it loads the pc and nothing
# else — so every 03 line must show the accumulator unchanged, and the code segment field is one
# word, four hex digits. The attract chain (tests/replays/attract.inp, no input) on the game binary
# under SDL's dummy drivers, object slot 0, the first 600 frames: the logos' scripts execute
# hundreds of jumps there.
#
# Needs: the game build (BIN, default ./vikings — make), DATA.DAT beside it, python3.
#   bash tests/obj_trace_check.sh
set -u
export V2_CONTENT=0   # the canon content: never the content/ pack of the repo root (v2_main.cpp)
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=${BIN:-vikings}
if [ ! -x "$ROOT/$BIN" ]; then echo "FAIL: $BIN not built (make)"; exit 1; fi
if [ ! -f "$ROOT/DATA.DAT" ]; then echo "SKIP: no DATA.DAT beside $BIN"; exit 0; fi
D=$(mktemp -d /tmp/lv_objtrace_XXXXXX)
ln -s "$ROOT/$BIN" "$D/vikings"; ln -s "$ROOT/ds_static.bin" "$D/ds_static.bin"; ln -s "$ROOT/exe_static.bin" "$D/exe_static.bin"
ln -s "$ROOT/vikings_keymap.cfg" "$D/vikings_keymap.cfg"; ln -s "$ROOT/DATA.DAT" "$D/DATA.DAT"
printf '# options\n' > "$D/v2_options.cfg"
( cd "$D" && env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy V2_FAST_VSYNC=1 V2_NOVSYNC=1 V2_VIEW_W=320 V2_TRACE_OBJECT=0 \
    timeout -k 5 120 ./vikings --replay-input="$ROOT/tests/replays/attract.inp" --max-frames=600 > run.log 2>&1; echo $? > rc.txt )
rc=$(cat "$D/rc.txt")
verdict=$(python3 -I - "$D/run.log" <<'EOF'
import re, sys
line_re = re.compile(rb'V2-OBJ-TRACE: obj=([0-9A-F]+) op=([0-9A-F]{2}) pc=([0-9A-F]{4})\xe2\x86\x92([0-9A-F]{4}) acc=([0-9A-F]+)\xe2\x86\x92([0-9A-F]+) es=([0-9A-F]+)\s*$')
total = jumps = 0; bad = []
for raw in open(sys.argv[1], 'rb'):
    if b'V2-OBJ-TRACE' not in raw: continue
    total += 1
    m = line_re.search(raw)
    if not m:
        bad.append(('a line of another shape', raw)); continue
    obj, op, pc0, pc1, acc0, acc1, es = m.groups()
    if len(es) != 4 or len(acc0) != 4 or len(acc1) != 4:
        bad.append(('a field wider than a word', raw)); continue
    if op == b'03':
        jumps += 1
        if acc0 != acc1: bad.append(('a jump that changes the accumulator', raw))
if jumps < 100:
    print(f"VOID {total} trace lines, {jumps} jumps: the run did not exercise the trace")
elif bad:
    what, raw = bad[0]
    print(f"BAD {len(bad)} of {total} lines wrong, the first — {what}: {raw.decode('utf-8', 'replace').strip()}")
else:
    print(f"OK {total} lines, {jumps} jumps with the accumulator unchanged, every field a word")
EOF
)
if [ "$rc" -ne 0 ]; then echo "FAIL: exit $rc (see $D/run.log)"; exit 1; fi
case "$verdict" in
    OK*) echo "PASS: ${verdict#OK }"; rm -rf "$D"; exit 0 ;;
    *)   echo "FAIL: ${verdict#* } (see $D/run.log)"; exit 1 ;;
esac
