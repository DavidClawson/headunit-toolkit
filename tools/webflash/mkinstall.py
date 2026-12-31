#!/usr/bin/env python3
"""mkinstall.py: one command from the company's firmware to the two USB sticks.

    python3 tools/webflash/mkinstall.py <LTTF133.img from the company> [-o build/install]

You supply the stock update image (ask the manufacturer for it). From it this
takes only the 8-byte header record our boot0 must hand stock Melis
(docs/boot0-handoff.md); nothing else of the vendor's goes into the install.
It then:

  1. checks the image is one our install fits: a stock boot0 with the record,
     a Melis package our boot0 can start, and the flash areas we use still
     empty in this firmware version;
  2. builds our boot0 (with your record), stage one and stage two;
  3. writes <out>/install/Update/LTTF133.img: our boot0, stage one, stage
     two. Stock's kernel, apps and your settings aren't touched;
  4. simulates the stock updater applying it to the flash this firmware
     would leave, and refuses if anything outside our three pieces changes;
  5. copies your image unchanged to <out>/uninstall/Update/LTTF133.img: the
     full return to stock, bootloader included.

Copy one folder's `Update` directory to the root of a FAT32 stick.
Runs entirely on this computer; nothing is downloaded or sent anywhere.

UNTESTED ON HARDWARE (docs/bench-queue.md entries 5 and 6): don't use the
install stick on a unit you depend on yet.
"""
import argparse, os, shutil, struct, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
BOOT0 = os.path.join(ROOT, "tools", "fel", "boot0")
DRAM = os.path.join(ROOT, "tools", "fel", "dram")
sys.path.insert(0, ROOT)
from headunit import ImageWTY  # noqa: E402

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
    if b0[0x30:0x34] == b"HUB0":
        fail("this image already carries our boot0: use the company's original")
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


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("stock", help="the stock LTTF133.img from the manufacturer")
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

    print("2. building our boot0, stage one and stage two")
    run(sys.executable, os.path.join(BOOT0, "mkrecord.py"), stock)
    run("make", "-s", "-C", BOOT0)
    run("make", "-s", "-C", DRAM, "stage1.fw", "app2.s2")

    print("3. writing the install image")
    inst = os.path.join(out, "install", "Update", "LTTF133.img")
    run(sys.executable, os.path.join(HERE, "mkupdate.py"),
        "--stage1", os.path.join(DRAM, "stage1.fw"), "--stage2", os.path.join(DRAM, "app2.s2"),
        "--boot0", os.path.join(BOOT0, "boot0.img"), "-o", inst)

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
    print("   only our boot0, stage one and stage two change")

    print("5. the uninstall stick: your image, unchanged")
    uninst = os.path.join(out, "uninstall", "Update", "LTTF133.img")
    os.makedirs(os.path.dirname(uninst), exist_ok=True)
    shutil.copyfile(stock, uninst)

    print(f"""
done:
  install    {os.path.dirname(os.path.dirname(inst))}/Update/
  uninstall  {os.path.dirname(os.path.dirname(uninst))}/Update/
Copy one Update folder to the root of a FAT32 stick, plug it into the unit
while it's running stock, and wait for it to restart. To uninstall, start
stock first (hold the status bar 3 s), then plug in the uninstall stick.

UNTESTED ON HARDWARE: docs/bench-queue.md entries 5 and 6 come first.""")


main()
