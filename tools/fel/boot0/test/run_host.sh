#!/bin/sh
# Host check of boot0's LZMA settings: test/run_host.sh <stock NOR backup>
set -e
D=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d)
cc -O2 -DZ7_ST -D_LZMA_SIZE_OPT -I"$D/third_party/lzma" \
   -o "$T/lzma_host" "$D/test/lzma_host.c" "$D/third_party/lzma/LzmaDec.c" 2>&1 | grep -v "warning\|note\|^ " || true
"$T/lzma_host" "$1"
python3 - "$1" <<'PY'
import lzma, struct, sys
d = open(sys.argv[1], "rb").read(); p = d[0x10000:0x120000]
for i in range(struct.unpack_from("<I", p, 32)[0]):
    e = p[64 + i * 368:64 + (i + 1) * 368]
    if e[:64].split(b"\0")[0] != b"melis-lzma": continue
    off, ln = struct.unpack_from("<II", e, 64)
    m = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(p[off:off + ln])
    h = 1469598103934665603
    for b in m: h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    print(f"python          out {len(m)} fnv {h:016x}")
PY
rm -rf "$T"
