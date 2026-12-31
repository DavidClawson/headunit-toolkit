#!/usr/bin/env python3
"""mkimage.py: boot0.bin (linked at 0x20000) -> boot0.img, the 48 KB NOR boot0
area: length rounded up to 8 KB, eGON.BT0 checksum set, padded with 0xFF to
0xC000 (the area stock boot0 occupies; 0xC000-0x10000 holds data and is never
part of the image)."""
import struct, sys

src, out = sys.argv[1], sys.argv[2]
img = bytearray(open(src, "rb").read())
if img[4:12] != b"eGON.BT0" or img[0x30:0x34] != b"HUB0":
    sys.exit(f"{src}: header missing")
n = (len(img) + 0x1FFF) & ~0x1FFF
if n > 0xC000:
    sys.exit(f"{src}: {len(img)} bytes, more than the 48 KB boot0 area")
img += bytes(n - len(img))
struct.pack_into("<I", img, 16, n)
struct.pack_into("<I", img, 12, 0x5F0A6C39)
struct.pack_into("<I", img, 12, sum(struct.unpack(f"<{n // 4}I", img)) & 0xFFFFFFFF)
img += b"\xff" * (0xC000 - n)
open(out, "wb").write(img)
print(f"{out}: {len(img)} bytes, eGON length {n:#x}, checksum {struct.unpack_from('<I', img, 12)[0]:#010x}")
