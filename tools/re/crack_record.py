#!/usr/bin/env python3
"""crack_record.py — test candidate SID -> record-tail transforms.

The record tail (record[+40..] of the 8-byte boot0 header record) is computed
from the chip's SID fuses at runtime, not stored (docs/standalone-install-tests.md,
"Static-RE findings"). The check is a 16-round XOR accumulation, so the tail is
likely a checksum of the SID bytes. This tool tests that hypothesis (and a few
others) offline, so U1 can be finished from a bench SID read without booting.

On the bench, read the fuses over FEL and feed them here:

    xfel sid                 # dumps the SID region; or read 0x03006200 / 0x030062e0
    python3 tools/re/crack_record.py --sid <hex> [--tail 9de90000]

--sid is the SID bytes as hex (concatenate the 0x03006200 region and the
0x030062e0 word if you have both). --tail is the known record tail from this
family's boot0 (default 9de90000, i.e. record.h). The tool prints a battery of
candidate transforms and flags any that reproduce the tail.

A match identifies the hash -> implement it in our boot0 (Phase 2). No match
means the T-Head hash is non-trivial; fall back to the static decode (Allwinner
D1 SDK objdump / a Ghidra T-Head spec) or a boot-loop test (write a candidate
record, boot, watch for "hardware error 3"). See the doc, "To finish U1".

    python3 tools/re/crack_record.py --selftest    # verify the tool's own logic
"""
import argparse
import sys
import zlib


def battery(sid: bytes):
    """Named candidate reductions of `sid`, each -> bytes to compare to the tail."""
    cands = {}
    n = len(sid)
    # direct 4-byte words
    for i in range(0, min(n - 3, 16), 4):
        cands[f"sid[{i}:{i + 4}]"] = sid[i:i + 4]
    if n >= 4:
        cands["sid[-4:]"] = sid[-4:]
    # XOR of 4-byte words -> one word
    if n >= 4:
        words = [sid[i:i + 4] for i in range(0, n - 3, 4)]
        x = bytes(4)
        for w in words:
            x = bytes(a ^ b for a, b in zip(x, w))
        cands["xor_words"] = x
    # XOR of every byte -> one byte (compare to tail[0])
    b = 0
    for s in sid:
        b ^= s
    cands["xor_bytes->tail[0]"] = bytes([b])
    # 32-bit reductions
    cands["crc32_le"] = zlib.crc32(sid).to_bytes(4, "little")
    cands["crc32_be"] = zlib.crc32(sid).to_bytes(4, "big")
    s32 = sum(sid) & 0xFFFFFFFF
    cands["sum_le"] = s32.to_bytes(4, "little")
    cands["sum_be"] = s32.to_bytes(4, "big")
    # XOR bytes into a 32-bit accumulator, little-endian positions (16-round-ish)
    acc = 0
    for i, s in enumerate(sid):
        acc ^= s << (8 * (i % 4))
    cands["xor_shifted_le"] = (acc & 0xFFFFFFFF).to_bytes(4, "little")
    return cands


def crack(sid: bytes, tail: bytes):
    rows = []
    for name, val in battery(sid).items():
        # match if equal, or equal to the tail truncated to this candidate's length
        match = val == tail or val == tail[:len(val)] or tail[:len(val)] == val
        rows.append((name, val.hex(), match))
    return rows


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--sid", help="SID bytes as hex (the fuse region(s))")
    p.add_argument("--tail", default="9de90000", help="known record tail (hex, default 9de90000)")
    p.add_argument("--selftest", action="store_true", help="verify the tool against a synthetic case")
    a = p.parse_args()

    if a.selftest:
        sid = bytes(range(16))
        tail = zlib.crc32(sid).to_bytes(4, "little")  # we "know" the answer is crc32_le
        rows = crack(sid, tail)
        hit = [r for r in rows if r[2]]
        print(f"selftest: sid={sid.hex()} tail(crc32_le)={tail.hex()}")
        for name, val, m in rows:
            print(f"  {'MATCH' if m else '     '} {name:22s} {val}")
        ok = any(r[0] == "crc32_le" and r[2] for r in rows)
        print("selftest:", "PASS" if ok else "FAIL")
        sys.exit(0 if ok else 1)

    if not a.sid:
        p.error("--sid is required (or use --selftest)")
    sid = bytes.fromhex(a.sid.replace(" ", "").replace(":", ""))
    tail = bytes.fromhex(a.tail)
    print(f"sid  ({len(sid)} bytes): {sid.hex()}")
    print(f"tail ({len(tail)} bytes): {tail.hex()}\n")
    rows = crack(sid, tail)
    for name, val, m in rows:
        print(f"  {'MATCH' if m else '     '} {name:22s} {val}")
    hits = [r[0] for r in rows if r[2]]
    print()
    if hits:
        print(f"candidate transform(s) reproduce the tail: {hits}")
        print("-> verify on the bench (write the record, boot, watch for 'hardware error'),")
        print("   then implement it in our boot0 (Phase 2).")
    else:
        print("no simple transform matched -> the T-Head hash is non-trivial.")
        print("next: static decode (Allwinner D1 SDK objdump / Ghidra T-Head spec),")
        print("or a boot-loop test. See docs/standalone-install-tests.md, 'To finish U1'.")


if __name__ == "__main__":
    main()
