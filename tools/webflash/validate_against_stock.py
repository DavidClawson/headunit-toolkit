#!/usr/bin/env python3
"""Prove sunxi_update.py understands the format: regenerate the stock image's
own DLINFO, MBR and V-checksums and assert they match byte-for-byte.

    python3 tools/webflash/validate_against_stock.py [stock/LTTF133.img]

Read-only. No hardware, no flashing.
"""
import sys, struct
sys.path.insert(0, "tools/webflash"); sys.path.insert(0, ".")
from headunit.imagewty import ImageWTY
import sunxi_update as su

img = ImageWTY.from_path(sys.argv[1] if len(sys.argv) > 1 else "stock/LTTF133.img")
ok = True

def check(label, got, want):
    global ok
    good = got == want
    ok = ok and good
    print(f"  {'OK ' if good else 'FAIL'}  {label}")
    if not good:
        print(f"        got  {got!r}\n        want {want!r}")

# 1. V-checksums are the LE u32 word sum of the paired item's data.
for part, vitem in (("melis_pkg_nor.fex", "Vmelis_pkg_nor.fex"),
                    ("data_udisk.fex",    "Vdata_udisk.fex")):
    want = struct.unpack("<I", img.read(vitem)[:4])[0]
    check(f"V word-sum {part}", su.word_sum32(img.read(part)), want)

# 2. DLINFO round-trips: parse -> rebuild -> identical (incl. CRC).
dl = img.read("dlinfo.fex")
rebuilt = su.build_dlinfo(su.parse_dlinfo(dl))
check("DLINFO rebuild byte-identical", rebuilt, dl)
check("DLINFO CRC recomputes", su.crc32(dl[4:]), struct.unpack("<I", dl[:4])[0])

# 3. MBR round-trips.
mbr = img.read("sunxi_mbr_nor.fex")
rebuilt_mbr = su.build_mbr(su.parse_mbr(mbr))
check("MBR rebuild byte-identical", rebuilt_mbr, mbr)
check("MBR CRC recomputes", su.crc32(mbr[4:]), struct.unpack("<I", mbr[:4])[0])

# 4. Physical mapping matches the decoded partitions.
parts = su.parse_mbr(mbr)
expect = {"bootA": 0x10000, "ROOTFS": 0x130000, "UDISK": 0xF20000}
for p in parts:
    phys = (p.start_sector << 9) + su.RESERVE
    if p.name in expect:
        check(f"{p.name} starts at {expect[p.name]:#x}", phys, expect[p.name])

print("\nALL CHECKS PASSED" if ok else "\nSOME CHECKS FAILED")
sys.exit(0 if ok else 1)
