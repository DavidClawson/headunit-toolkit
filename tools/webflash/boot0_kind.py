"""boot0_kind.py: which boot0 is this 48 KB?

    kind(b0, stock=None) -> "own"      our own boot0 (tools/fel/boot0, "HUB0")
                            "patched"  stock + our FEL window and selector
                                       (tools/fel/bootsel/mkboot0.py, "v2")
                            "stock"    an eGON.BT0 with neither
                            None       none of these: bad header or checksum, or a partial patch

With `stock` given, "patched" also requires that nothing differs from that stock
boot0 except the bytes mkboot0.py is meant to change. That matters: a boot0 that
is wrong anywhere else could leave a unit that only the clip recovers.
"""
import struct

LOAD = 0x20000
SITES = (0x28c48, 0x28c66, 0x28d3c)          # the three redirected instructions
STUB_AT, STUB_END = 0x2b800, 0x2c000         # the stub, in stock's padding
ALLOWED = [(0xC, 0x10)] + [(s - LOAD, s - LOAD + 4) for s in SITES] + [(STUB_AT - LOAD, STUB_END - LOAD)]


def _jal_target(b0, at):
    w = struct.unpack_from("<I", b0, at - LOAD)[0]
    if w & 0x7F != 0x6F:
        return None
    off = ((w >> 31) << 20) | (((w >> 12) & 0xFF) << 12) | (((w >> 20) & 1) << 11) | (((w >> 21) & 0x3FF) << 1)
    return at + (off - (1 << 21) if off & (1 << 20) else off)


def bootable(b0):
    if len(b0) != 0xC000 or b0[4:12] != b"eGON.BT0" or struct.unpack_from("<I", b0, 16)[0] != 0xC000:
        return False
    want = struct.unpack_from("<I", b0, 12)[0]
    total = sum(struct.unpack(f"<{len(b0) // 4}I", b0)) - want + 0x5F0A6C39
    return total & 0xFFFFFFFF == want


def kind(b0, stock=None):
    b0 = bytes(b0)
    if not bootable(b0):
        return None
    if b0[0x30:0x34] == b"HUB0":
        return "own"
    targets = [_jal_target(b0, s) for s in SITES]
    ours = [t is not None and STUB_AT <= t < STUB_END for t in targets]
    if not any(ours):
        return "stock"
    if not all(ours):
        return None                          # e.g. the early build with the FEL window only
    if stock is not None:
        if len(stock) != len(b0):
            return None
        for i in range(len(b0)):
            if b0[i] != stock[i] and not any(lo <= i < hi for lo, hi in ALLOWED):
                return None
    return "patched"
