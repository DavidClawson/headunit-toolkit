#!/usr/bin/env bash
# clip-restore.sh: with the Pico and clip, back the chip up (two matching reads),
# write a full 16 MB image, read it back and compare.
#
#   tools/fel/clip-restore.sh stock/nor/restore-v2-20261209.bin
#   tools/fel/clip-restore.sh --backup-only
#
# 12 V MUST BE DISCONNECTED while the clip is on.
set -euo pipefail
source "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/host.sh"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
NOR="$ROOT/stock/nor"; mkdir -p "$NOR"
IMG="${1:?usage: $0 <16 MB image> | --backup-only}"
if [ "$IMG" != --backup-only ]; then
  [ -f "$IMG" ] || { echo "no such file: $IMG"; exit 1; }
  [ "$(file_size "$IMG")" -eq 16777216 ] || { echo "$IMG is not a full 16 MB image"; exit 1; }
  python3 - "$ROOT" "$IMG" <<'PY'
import sys
sys.path.insert(0, sys.argv[1] + "/tools/webflash")
from boot0_kind import kind
k = kind(open(sys.argv[2], "rb").read(0xC000))
if k is None: sys.exit("the image's boot0 has a bad header or checksum, or is a partial patch: not writing")
print("image's boot0:", {"own": "OUR OWN (its FEL window doesn't work: you'd need the clip again)",
                         "patched": "stock + FEL window + selector (v2)", "stock": "stock"}[k])
PY
fi
command -v flashrom >/dev/null || { echo "flashrom isn't installed"; exit 1; }
P="$(pico_port)" || exit 1
F=(flashrom -p "serprog:dev=$P:115200,spispeed=4M" -c "XM25QH128C/XM25QH128D")
read -r -p "12 V unplugged and clip seated (red = pin 1)? [y/N] " ok
[[ "$ok" == [yY] ]] || exit 1
B="$NOR/clip-read-$(date +%Y%m%d-%H%M%S).bin"
echo "== Reading chip (1/2) -> $B"; "${F[@]}" -r "$B"
echo "== Reading chip (2/2)"; "${F[@]}" -r "$B.check"
cmp "$B" "$B.check" || { echo "Reads differ: reseat the clip and run again. Nothing was written."; exit 1; }
rm "$B.check"; echo "backup: $B"
[ "$IMG" != --backup-only ] || exit 0
echo "== Writing $IMG"; "${F[@]}" -w "$IMG"
echo "== Reading back"; "${F[@]}" -r "$NOR/clip-after.bin"
cmp "$NOR/clip-after.bin" "$IMG" || { echo "CHIP DIFFERS FROM THE IMAGE. Don't power on; reseat the clip and rerun."; exit 1; }
rm "$NOR/clip-after.bin"
echo "MATCHES. Unplug the Pico, take the clip off, then connect 12 V."
