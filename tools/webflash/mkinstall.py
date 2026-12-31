#!/usr/bin/env python3
"""mkinstall.py: one command from the company's firmware to the two USB sticks.

    python3 tools/webflash/mkinstall.py <LTTF133.img from the company> [-o build/install]

You supply the stock update image (ask the manufacturer for it). It then:

  1. checks the image is one our install fits: a stock boot0, a Melis package
     our loader can start, and the flash areas we use still empty in this
     firmware version;
  2. builds the boot0, stage one and stage two. --boot0 picks which boot0:
       patched (default)  your stock boot0 with our FEL window and selector
                          added (tools/fel/bootsel). Every fallback has been
                          tested on the bench since 2026-11-26.
       own                our own boot0 (tools/fel/boot0). EXPERIMENTAL: its FEL
                          window doesn't work yet and it has only started
                          stock over FEL, so a bad install needs the SPI clip;
  3. writes <out>/install/Update/LTTF133.img: your own image with those three
     pieces swapped in (graft.py). The updater rewrites stock's kernel and apps
     with the same bytes, and clears our firmware's saved settings (0x12F000);
  4. simulates the stock updater applying it to the flash this firmware
     would leave, and refuses if anything outside our three pieces changes;
  5. copies your image unchanged to <out>/uninstall/Update/LTTF133.img: the
     full return to stock, bootloader included.

Copy one folder's `Update` directory to the root of a FAT32 stick.
Runs entirely on this computer; nothing is downloaded or sent anywhere. Both
sticks contain vendor code from your image: they're for your unit, not to share.

Bench status (docs/devlog.md, 2026-12-30): an image built this way installed on one
stock unit, with the 2026-11-28 stage two. The stage two this builds is newer and
hasn't run on a unit yet: don't use it on one you depend on.
"""
import argparse, lzma, os, shutil, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
BOOT0 = os.path.join(ROOT, "tools", "fel", "boot0")
DRAM = os.path.join(ROOT, "tools", "fel", "dram")
BOOTSEL = os.path.join(ROOT, "tools", "fel", "bootsel")
sys.path.insert(0, ROOT)
sys.path.insert(0, HERE)
from headunit import ImageWTY  # noqa: E402
from boot0_kind import kind  # noqa: E402

STAGE1_AT, STAGE2_AT, UDISK_AT = 0x120000, 0xD20000, 0xF20000
MELIS_AT, DATA_AT = 0x10000, 0x130000


def fail(msg):
    sys.exit(f"mkinstall: {msg}")


def run(*cmd):
    r = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        fail(f"step failed: {' '.join(cmd)}")
    return r.stdout


def check_stock(img):
    """Everything our install assumes about this firmware version."""
    b0 = bytes(img.read("boot0_nor.fex"))
    melis = bytes(img.read("melis_pkg_nor.fex"))
    data = bytes(img.read("data_udisk.fex"))
    if len(b0) != 0xC000 or b0[4:12] != b"eGON.BT0":
        fail("no stock boot0 in this image")
    if kind(b0) != "stock":
        fail("this image's boot0 isn't an untouched stock one: use the company's original")
    if MELIS_AT + len(melis) > STAGE1_AT:
        fail(f"Melis package runs past {STAGE1_AT:#x}: this firmware uses the area stage one needs")
    if struct.unpack_from("<I", melis, 16)[0] != 0x89119800:
        fail("Melis package magic not found: a different boot0/package format")
    count = struct.unpack_from("<I", melis, 32)[0]
    names = [melis[64 + i * 368:64 + i * 368 + 64].split(b"\0")[0].decode("ascii", "replace") for i in range(min(count, 8))]
    if "melis-lzma" not in names and "melis" not in names:
        fail(f"Melis package items {names}: our boot0 starts 'melis-lzma' or 'melis' only")
    if DATA_AT + len(data) > UDISK_AT:
        fail("data partition runs into UDISK: unexpected layout")
    tail = data[STAGE2_AT - DATA_AT:]
    if any(tail):
        fail(f"this firmware's data partition uses {STAGE2_AT:#x}.., where stage two goes")
    return b0, melis, data, names


def check_record(b0, melis):
    """Our own boot0 derives the header record from a table at a fixed offset in Melis
    (main.c CHECK_BUF_OFF). Another firmware version may move it, so compare the result
    with the record this version's stock boot0 carries at 0xf0 (chip type 0x7400)."""
    for i in range(struct.unpack_from("<I", melis, 32)[0]):
        e = 64 + i * 368
        if melis[e:e + 64].split(b"\0")[0] == b"melis-lzma":
            off, n = struct.unpack_from("<II", melis, e + 64)
            m = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(melis[off:off + n])
            break
    else:
        fail("--boot0 own needs a melis-lzma package")
    k = 0
    for x in m[0xb8f8:0xb908]:
        k ^= x
    rec = bytes([0x00, 0x52, 0x41, 0x57, 0x74 ^ k, 0x00 ^ k, 0, 0])
    if b0[0xF0:0xF8] != rec:
        fail("this firmware version keeps its record table elsewhere: our own boot0 couldn't start stock")


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("stock", help="the stock LTTF133.img from the manufacturer")
    p.add_argument("--boot0", choices=("patched", "own"), default="patched", help="see step 2 above")
    p.add_argument("-o", "--out", default=os.path.join(ROOT, "build", "install"))
    a = p.parse_args()
    stock = os.path.abspath(a.stock)
    out = os.path.abspath(a.out)

    print("1. checking the stock image")
    try:
        img = ImageWTY.from_path(stock)
        for item in ("boot0_nor.fex", "melis_pkg_nor.fex", "data_udisk.fex"):
            img.read(item)
    except (ValueError, KeyError, OSError) as e:
        fail(f"{a.stock} isn't a full stock update image ({e}): use the file the manufacturer sent")
    b0, melis, data, names = check_stock(img)
    print(f"   stock boot0, Melis package {names}, the areas we use are empty")

    print(f"2. building boot0 ({a.boot0}), stage one and stage two")
    if a.boot0 == "patched":
        os.makedirs(out, exist_ok=True)
        boot0 = os.path.join(out, "boot0-patched.img")
        run(sys.executable, os.path.join(BOOTSEL, "mkboot0.py"), stock, "-o", boot0)
    else:
        check_record(b0, melis)
        run("make", "-s", "-C", BOOT0)
        boot0 = os.path.join(BOOT0, "boot0.img")
    if kind(open(boot0, "rb").read(), b0) != a.boot0:
        fail(f"{boot0} isn't the boot0 we meant to build")
    run("make", "-s", "-C", DRAM, "stage1.fw", "app2.s2")

    print("3. writing the install image")
    inst = os.path.join(out, "install", "Update", "LTTF133.img")
    os.makedirs(os.path.dirname(inst), exist_ok=True)
    run(sys.executable, os.path.join(HERE, "graft.py"), stock,
        "--stage1", os.path.join(DRAM, "stage1.fw"), "--stage2", os.path.join(DRAM, "app2.s2"),
        "--boot0", boot0, "-o", inst)

    print("4. simulating the stock updater on the flash this firmware leaves")
    nor = bytearray(b"\xff" * 0x1000000)
    nor[0:len(b0)] = b0
    nor[MELIS_AT:MELIS_AT + len(melis)] = melis
    nor[DATA_AT:DATA_AT + len(data)] = data
    sim_nor = os.path.join(out, ".sim-nor.bin")
    os.makedirs(out, exist_ok=True)
    open(sim_nor, "wb").write(nor)
    try:
        sim = run(sys.executable, os.path.join(HERE, "sim_flash.py"), inst, sim_nor)
    finally:
        os.remove(sim_nor)
    if "SIMULATION PASSED" not in sim:
        sys.stderr.write(sim)
        fail("simulation failed")
    print("   only boot0, stage one and stage two change")

    print("5. the uninstall stick: your image, unchanged")
    uninst = os.path.join(out, "uninstall", "Update", "LTTF133.img")
    os.makedirs(os.path.dirname(uninst), exist_ok=True)
    shutil.copyfile(stock, uninst)

    print(f"""
done:
  install    {os.path.dirname(os.path.dirname(inst))}/Update/
  uninstall  {os.path.dirname(os.path.dirname(uninst))}/Update/
Copy one Update folder to the root of a FAT32 stick, plug it into the unit
while it's running stock, wait for it to restart, then pull the stick. To uninstall, start
stock first (hold the status bar 3 s), then plug in the uninstall stick.

This kind of image has installed on one stock unit; this stage two build is newer
and hasn't run on a unit yet (docs/devlog.md, 2026-12-30).""")


main()
