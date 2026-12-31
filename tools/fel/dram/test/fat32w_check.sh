#!/bin/sh
# fat32w.c on FAT32 images made by newfs_msdos and mtools: superfloppy, MBR-partitioned,
# 32 KB clusters, a fragmented volume with files already on it; checked with mtools
# and fsck_msdos. Refusals: FAT16, a full disk. Needs macOS newfs_msdos/fsck_msdos and mtools.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cc -O1 -Wall -Wextra -DHOST -o "$T/fw" fat32w_host.c ../fat32w.c
head -c 16777216 /dev/urandom > "$T/src.bin"
fail=0
mkvol() {   # path MB fat-type sectors-per-cluster (newfs_msdos wants a ./ path to an existing file, and its size)
	mkfile -n "${2}m" "$1" && (cd "$(dirname "$1")" && newfs_msdos -F "$3" ${4:+-c $4} -s $(($2 * 2048)) "./$(basename "$1")" >/dev/null 2>&1)
}
ok() { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }

check() {   # image, offset (bytes) of the volume, expected name
	r=$("$T/fw" "$1" "$T/src.bin") || { bad "$1: $r"; return; }
	set -- "$1" "$2" "$3" $r
	[ "$4" = "$3" ] || bad "name $4, wanted $3"
	mcopy -n -i "$1@@$2" "::$4" "$T/out.bin"
	cmp -s "$T/out.bin" "$T/src.bin" && ok "$(basename $1): $4 reads back identical through mtools" || bad "$4 differs"
	[ "$(crc32 "$T/src.bin" 2>/dev/null || python3 -c "import zlib,sys;print('%08x'%zlib.crc32(open(sys.argv[1],'rb').read()))" "$T/src.bin")" = "$5" ] && ok "crc $5" || bad "crc"
	vol="$1"; [ "$2" = 0 ] || { dd if="$1" of="$T/vol" bs=1m skip=$(($2 / 1048576)) 2>/dev/null; vol="$T/vol"; }
	fsck_msdos -n "$vol" > "$T/fsck" 2>&1 && ! grep -qi "lost\|error\|fix" "$T/fsck" && ok "fsck_msdos clean" || { bad "fsck"; cat "$T/fsck"; }
}

echo "superfloppy, 64 MB, 512-byte clusters"
mkvol "$T/a.img" 64 32 1
check "$T/a.img" 0 FLASH00.BIN
check "$T/a.img" 0 FLASH01.BIN

echo "superfloppy, 4 GB, 32 KB clusters"
mkvol "$T/e.img" 4096 32 64
check "$T/e.img" 0 FLASH00.BIN
rm -f "$T/e.img"

echo "MBR, partition at 1 MB, 1 GB, 8 KB clusters, files already there with holes"
mkvol "$T/v.img" 1024 32 16
for i in 1 2 3 4 5 6; do head -c 3000000 /dev/urandom > "$T/f$i"; mcopy -i "$T/v.img" "$T/f$i" "::FILE$i.DAT"; done
mmd -i "$T/v.img" ::UPDATE; mcopy -i "$T/v.img" "$T/f1" ::UPDATE/LTTF133.IMG
mcopy -i "$T/v.img" "$T/f1" "::FLASH00.BIN"
mdel -i "$T/v.img" ::FILE2.DAT ::FILE4.DAT
python3 - "$T/v.img" "$T/b.img" <<'PY'
import sys, struct
v = open(sys.argv[1], 'rb').read()
mbr = bytearray(512)
mbr[446:462] = bytes([0, 0, 0, 0, 0x0C, 0, 0, 0]) + struct.pack('<II', 2048, len(v) // 512)
mbr[510:512] = b'\x55\xaa'
open(sys.argv[2], 'wb').write(bytes(mbr) + bytes(2047 * 512) + v)
PY
check "$T/b.img" 1048576 FLASH01.BIN
cmp -s <(mcopy -n -i "$T/b.img@@1048576" ::FILE3.DAT -) "$T/f3" && ok "other files unchanged" || bad "FILE3 changed"
cmp -s <(mcopy -n -i "$T/b.img@@1048576" ::UPDATE/LTTF133.IMG -) "$T/f1" && ok "Update/LTTF133.IMG unchanged" || bad "update file changed"

echo "refusals"
mkvol "$T/c.img" 64 16
r=$("$T/fw" "$T/c.img" "$T/src.bin" || true); case "$r" in *FAT12/16*) ok "FAT16: $r";; *) bad "FAT16: $r";; esac
mkvol "$T/d.img" 40 32 1
head -c 30000000 /dev/urandom > "$T/big"; mcopy -i "$T/d.img" "$T/big" ::BIG.DAT
cp "$T/d.img" "$T/d0.img"
r=$("$T/fw" "$T/d.img" "$T/src.bin" || true); case "$r" in *space*) ok "full: $r";; *) bad "full: $r";; esac
cmp -s "$T/d.img" "$T/d0.img" && ok "full disk left byte-identical" || bad "full disk was written"
head -c 512 /dev/zero > "$T/z.img"; head -c 1048576 /dev/zero >> "$T/z.img"
r=$("$T/fw" "$T/z.img" "$T/src.bin" || true); case "$r" in *"no FAT32"*) ok "blank: $r";; *) bad "blank: $r";; esac
[ $fail = 0 ] && echo "ALL PASSED" || { echo "FAILURES"; exit 1; }
