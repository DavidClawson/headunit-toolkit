#!/usr/bin/env python3
"""graft.py: put our firmware inside the user's own LTTF133.img, changing as little as possible.

mkupdate.py builds a new container with our own partition table. This keeps the vendor's
container, items, table and download map, and changes only contents:

    BNOR_0      optionally replaced, same size (--boot0)
    DATA_UDISK  stage two at NOR 0xD20000, inside the item's zero tail (same size)
    MELIS_PKG   stage one at NOR 0x120000: the item grows by 8 KB, still inside bootA, so
                it moves to the end of the file
    V items     the two word sums; and the header's image size

The result contains vendor firmware: for the user's own unit, never publish it.

    graft.py stock/LTTF133.img --stage1 stage1.fw --stage2 app2.s2 [--boot0 b0.img] -o out.img
"""
import argparse, os, struct, sys
sys.path[:0] = [os.path.dirname(os.path.abspath(__file__)), os.getcwd()]
import sunxi_update as su

BOOTA, ROOTFS, S1, S2 = 0x10000, 0x130000, 0x120000, 0xD20000

def main():
    p = argparse.ArgumentParser()
    p.add_argument("vendor"); p.add_argument("--stage1", required=True); p.add_argument("--stage2", required=True)
    p.add_argument("--boot0"); p.add_argument("-o", "--out", required=True)
    a = p.parse_args()
    rd = lambda f: open(f, "rb").read()
    d = bytearray(rd(a.vendor)); s1 = rd(a.stage1); s2 = rd(a.stage2)
    assert d[:8] == b"IMAGEWTY" and s1[:4] == b"HUFW" and s2[:4] == b"HUS2"
    assert struct.unpack_from("<I", d, 24)[0] == len(d), "header image size"
    n = struct.unpack_from("<I", d, 0x3C)[0]
    hdr = {}
    for i in range(n):
        o = 0x400 + i * 0x400
        hdr[bytes(d[o + 16:o + 32]).rstrip(b"\0").decode()] = o
    def loc(k):
        st, _, ln, _, off = struct.unpack_from("<5I", d, hdr[k] + 292); return st, ln, off
    def vsum(k, data):
        _, ln, off = loc(k); assert ln == 4
        struct.pack_into("<I", d, off, su.word_sum32(bytes(data)))
    def check(k, data):
        _, _, off = loc(k); assert struct.unpack_from("<I", d, off)[0] == su.word_sum32(bytes(data)), k

    parts = {q.name: ((q.start_sector << 9) + 0xC000, q.len_sectors << 9)
             for q in su.parse_mbr(bytes(d[loc("1234567890___MBR")[2]:][:16384]))}
    assert parts["bootA"] == (BOOTA, 0x120000) and parts["ROOTFS"][0] == ROOTFS, parts

    _, ln, off = loc("DATA_UDISK_FEX00"); u = d[off:off + ln]; check("VDATA_UDISK_FEX0", u)
    r = S2 - ROOTFS; assert r + len(s2) <= ln and not any(u[r:]), "stage two area is in use"
    u[r:r + len(s2)] = s2; d[off:off + ln] = u; vsum("VDATA_UDISK_FEX0", u)

    _, ln, off = loc("MELIS_PKG_NOR_FE"); m = d[off:off + ln]; check("VMELIS_PKG_NOR_F", m)
    assert ln == S1 - BOOTA and len(s1) <= 0x2000
    m = m + s1.ljust(0x2000, b"\xff"); vsum("VMELIS_PKG_NOR_F", m)
    d += b"\0" * (-len(d) % 1024); new = len(d); d += m
    struct.pack_into("<5I", d, hdr["MELIS_PKG_NOR_FE"] + 292, len(m), 0, len(m), 0, new)

    if a.boot0:
        b = rd(a.boot0); st, ln, off = loc("1234567890BNOR_0"); assert len(b) == ln == 0xC000
        d[off:off + ln] = b
    struct.pack_into("<I", d, 24, len(d))
    open(a.out, "wb").write(d); print(f"{a.out}: {len(d)} bytes, boot0 {'replaced' if a.boot0 else 'unchanged'}")
main()
