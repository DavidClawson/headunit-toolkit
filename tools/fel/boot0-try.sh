#!/usr/bin/env bash
# boot0-try.sh: run our own boot0 (tools/fel/boot0) from SRAM under FEL. Nothing
# is written to the flash. Start from a fresh catch (fel-catch.sh, then power
# on), without `xfel ddr`: the point is that boot0 sets up clocks and DRAM itself.
#
#   tools/fel/boot0-try.sh test    # clocks, DRAM, read + unpack stock, return, print the log
#   tools/fel/boot0-try.sh stock   # ... and start stock (the USB link drops: watch the screen)
#   tools/fel/boot0-try.sh stock-nouart   # the same with no UART on: expected to hang (docs/session-a.md)
#   tools/fel/boot0-try.sh ours    # start our firmware from NOR as the picker would
#   tools/fel/boot0-try.sh pick    # the power-up decision, without the FEL window
#   tools/fel/boot0-try.sh log     # print the log of the last run (it stays in SRAM)
set -e
XFEL="${XFEL:-$HOME/src/xfel/xfel}"
HERE=$(cd "$(dirname "$0")" && pwd)
BIN="$HERE/boot0/boot0.bin"
case "${1:-test}" in
	test) MODE=1 ;; stock) MODE=2 ;; stock-nouart) MODE=5 ;; ours) MODE=3 ;; pick) MODE=4 ;;
	log) MODE= ;;
	*) echo "usage: $0 test|stock|stock-nouart|ours|pick|log" >&2; exit 2 ;;
esac
print_log() {
	T=$(mktemp)
	"$XFEL" read 0x27000 4096 "$T" >/dev/null
	python3 - "$T" <<'PY'
import struct, sys
d = open(sys.argv[1], "rb").read()
if d[:4] != b"FLOG":
    sys.exit("no log at 0x27000")
n = struct.unpack_from("<I", d, 4)[0]
print(d[8:8 + min(n, len(d) - 8)].decode("ascii", "replace"), end="")
PY
	rm -f "$T"
}
if [ -z "$MODE" ]; then print_log; exit 0; fi
[ -f "$BIN" ] || { echo "build it first: make -C tools/fel/boot0" >&2; exit 1; }
"$XFEL" version >/dev/null || { echo "no FEL device (fel-catch.sh, then power on)" >&2; exit 1; }
"$XFEL" write 0x20000 "$BIN" >/dev/null
"$XFEL" write32 0x20038 "$MODE"
echo "running boot0 (mode $1)..."
if [ "$MODE" = 1 ]; then
	"$XFEL" exec 0x20040
	print_log
else
	"$XFEL" exec 0x20040 || true
	echo "boot0 jumped (or failed and returned): if the unit is still in FEL, '$0 log' shows why"
fi
