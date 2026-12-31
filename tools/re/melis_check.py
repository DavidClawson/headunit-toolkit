#!/usr/bin/env python3
"""melis_check.py — reproduce the Option 2 static analysis of the stock
Melis boot0-header-record check in one command.

The record check documented in docs/standalone-install-tests.md ("Static-RE
findings") lives in the unpacked Melis image. This tool unpacks that image
from a NOR dump or a stock LTTF133.img, then disassembles the check function
and the two SID getters with riscv64-elf-objdump, so the findings are
reproducible without re-deriving the offsets by hand.

    python3 tools/re/melis_check.py disasm  stock/nor/dump1.bin   # the whole analysis
    python3 tools/re/melis_check.py unpack  stock/LTTF133.img -o build/melis.bin
    python3 tools/re/melis_check.py rodata  stock/nor/dump1.bin

`disasm` is the one-command mode: it unpacks, prints the header, dumps the
compare-buffer / error-string rodata, searches for the known record tail, and
disassembles both the check function and the SID getters.

Addresses are for the LTTF133 firmware version analysed on 2026-12-08. A
different firmware version may move them — re-locate the check via the
"hardware error N" strings, which sit just above the compare buffer.

T-Head custom-0 instructions (opcode 0x0b) in the hash loop disassemble as
`.insn` with the stock GNU objdump; that is the open blocker for the exact
SID->record hash (see the doc, "To finish U1"). Nothing here touches hardware.
"""
import argparse
import lzma
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))

PKG_AT = 0x10000            # toc1 boot package in NOR (docs/boot0-handoff.md)
PKG_MAGIC = 0x89119800
BASE = 0x40000000           # where boot0 unpacks Melis

# Offsets into the unpacked Melis image for this firmware version.
CHECK_AT, CHECK_END = 0xAAEC, 0xAC80    # record-check function
GETTER_AT, GETTER_END = 0x3EC0, 0x4010  # SID getters + their helpers
RODATA_AT, RODATA_END = 0xB8F8, 0xB970  # compare buffer, "AW", "hardware error N"
KNOWN_TAIL = bytes.fromhex("9de90000")  # record[+40..43] on this family


def load_package(path):
    """toc1 boot-package bytes from a full NOR dump or a stock LTTF133.img."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] == b"IMAGEWTY":
        sys.path.insert(0, ROOT)
        from headunit import ImageWTY  # noqa: E402
        return bytes(ImageWTY.from_path(path).read("melis_pkg_nor.fex"))
    return data[PKG_AT:]


def parse_items(pkg):
    magic = struct.unpack_from("<I", pkg, 16)[0]
    if magic != PKG_MAGIC:
        sys.exit(f"melis_check: package magic {magic:#010x} != {PKG_MAGIC:#010x} "
                 f"at +16 — is {PKG_AT:#x} the right NOR offset for this firmware?")
    count = struct.unpack_from("<I", pkg, 32)[0]
    items = []
    for i in range(count):
        base = 64 + i * 368
        name = pkg[base:base + 64].split(b"\0")[0].decode("ascii", "replace")
        off = struct.unpack_from("<I", pkg, base + 64)[0]
        ln = struct.unpack_from("<I", pkg, base + 68)[0]
        items.append((name, off, ln))
    return items


def unpack_melis(path):
    """Return (item_name, unpacked_melis_bytes)."""
    pkg = load_package(path)
    for name, off, ln in parse_items(pkg):
        if name.split("-")[0] == "melis" or name.startswith("melis"):
            comp = pkg[off:off + ln]
            try:
                out = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(comp)
            except lzma.LZMAError as e:
                sys.exit(f"melis_check: LZMA decode of '{name}' failed: {e}")
            return name, out
    sys.exit("melis_check: no melis item found in the package")


def disasm_window(blob, start, end):
    """Disassemble blob[start:end] (vaddr BASE+start) with riscv64-elf-objdump."""
    exe = shutil.which("riscv64-elf-objdump")
    if not exe:
        sys.exit("melis_check: riscv64-elf-objdump not found — build the D1/F133 "
                 "toolchain (brew install riscv64-elf-gcc, or the Allwinner SDK "
                 "objdump). GNU objdump alone shows T-Head ops as .insn.")
    with tempfile.NamedTemporaryFile(suffix=".bin", delete=False) as tf:
        tf.write(blob[start:end])
        tmp = tf.name
    try:
        r = subprocess.run(
            [exe, "-D", "-b", "binary", "-m", "riscv:rv64",
             f"--adjust-vma={BASE + start}", tmp],
            capture_output=True, text=True)
        return r.stdout
    finally:
        os.unlink(tmp)


def print_header(blob):
    print("== Melis header ==")
    print(f"  +0  jump      : {blob[0:4].hex()}")
    print(f"  +4  tag       : {blob[4:12]!r}   (expect b'opensbi\\0')")
    print(f"  +28 version   : {blob[28:36]!r}  (expect b'CHKv1.0\\0')")
    print(f"  +36 record    : {blob[36:44].hex()}  (boot0 writes the 8-byte record here; "
          f"zero in the raw image)")
    print(f"  +44 run addr  : {struct.unpack_from('<I', blob, 44)[0]:#010x}")


def rodata_and_tail(blob):
    print("\n== compare-buffer / error-string rodata ==")
    seg = blob[RODATA_AT:RODATA_END]
    for i in range(0, min(len(seg), 0x20), 8):
        print(f"  {BASE + RODATA_AT + i:#x}: {seg[i:i + 8].hex()}  {seg[i:i + 8]!r}")
    hits = []
    j = blob.find(KNOWN_TAIL)
    while j >= 0:
        hits.append(j)
        j = blob.find(KNOWN_TAIL, j + 1)
    print(f"\n  known record tail {KNOWN_TAIL.hex()} in image: "
          f"{[hex(h) for h in hits] if hits else 'NOT FOUND -> tail is computed from SID at runtime (Option 2 premise holds)'}")


def cmd_disasm(path, _a):
    name, blob = unpack_melis(path)
    print(f"== unpacked '{name}' -> {len(blob)} bytes ({len(blob):#x}) ==")
    print_header(blob)
    rodata_and_tail(blob)
    print(f"\n== SID getters + helpers  ({BASE + GETTER_AT:#x}..{BASE + GETTER_END:#x}) ==")
    print(disasm_window(blob, GETTER_AT, GETTER_END))
    print(f"== record check  ({BASE + CHECK_AT:#x}..{BASE + CHECK_END:#x}) ==")
    print(disasm_window(blob, CHECK_AT, CHECK_END))
    print("== mapped logic (see docs/standalone-install-tests.md) ==")
    print("  err4: *(u32*)0x030062e0 != 0 | gate(SID 0x03006200)==0 -> skip check")
    print("  err1: record[+38..39] != 'AW' or count>4 | err2: type!=0x5 | err3: tail!=hash(SID)")
    print("  tail = 16-round XOR hash of SID; T-Head custom-0 ops show as .insn (the U1 blocker)")


def cmd_unpack(path, a):
    name, blob = unpack_melis(path)
    out = a.out or os.path.join(ROOT, "build", "melis-unpacked.bin")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "wb") as f:
        f.write(blob)
    print(f"unpacked '{name}' -> {len(blob)} bytes ({len(blob):#x}) -> {out}")
    print_header(blob)
    print(f"\nNOTE: {out} is a vendor-derived blob; build/ is gitignored. "
          f"Delete it when done (the repo ships no vendor firmware).")


def cmd_rodata(path, _a):
    _name, blob = unpack_melis(path)
    rodata_and_tail(blob)


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    for name, fn, help_ in [("disasm", cmd_disasm, "unpack + disassemble the check & getters (one command)"),
                            ("unpack", cmd_unpack, "unpack Melis to a file"),
                            ("rodata", cmd_rodata, "dump the compare-buffer rodata + tail search")]:
        s = sub.add_parser(name, help=help_)
        s.add_argument("source", help="NOR dump (e.g. stock/nor/dump1.bin) or stock LTTF133.img")
        s.set_defaults(fn=fn)
        if name == "unpack":
            s.add_argument("-o", "--out", help="output path (default build/melis-unpacked.bin)")
    a = p.parse_args()
    a.fn(a.source, a)


if __name__ == "__main__":
    main()
