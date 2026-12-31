#!/usr/bin/env python3
"""sim_flash.py — simulate the stock updater applying our image to a NOR dump.

Replays the REAL /mod/update.mod loop against a COPY of a 16 MB NOR dump, then
reports exactly what changed. Purely offline: never touches hardware, never
writes the dump back.

    python3 tools/webflash/sim_flash.py build/webflash/LTTF133.img stock/nor/<dump>.bin

Verified behaviour (see tools/webflash/README.md and the RE notes):
  * The write START is the partition's start sector, found by looking the DLINFO
    entry's NAME up in the MBR/GPT. The entry's own addr_lo is IGNORED. A name
    with no matching partition => "Sunxi_Get_GptPart_info Fail!", no write
    (this is the "stuck at 0%" we saw on the bench).
  * phys = (sector<<9)+0xC000.  Erase len = the partition's length.
  * Data comes from the IMAGEWTY item named by the entry's dl_filename.
  * Verify = LE u32 word-sum of the written bytes vs the paired V-item.
"""
import os, sys, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.getcwd())
import sunxi_update as su
from boot0_kind import kind
from headunit.imagewty import ImageWTY

def main():
    img_path, nor_path = sys.argv[1], sys.argv[2]
    img = ImageWTY.from_path(img_path)
    nor = bytearray(open(nor_path, "rb").read())
    orig = bytes(nor)
    N = len(nor)
    print(f"image {img_path}  ({len(img.data):,} B, {img.num_files} items)")
    print(f"flash {nor_path}  ({N:,} B)\n")

    by_sub = {f.sub_type: f for f in img.files}

    ver = img.read(by_sub["1234567890___VER"]) if "1234567890___VER" in by_sub else b""
    gate = ver.split(b"\0")[0]
    print(f"version gate: {gate!r} -> {'BYPASS (force_update)' if gate==b'force_update' else 'compared'}")

    # Step 4 (Boot0) runs before any payload write. A missing BNOR_0 item makes
    # the updater malloc(0)->NULL and ABORT the whole update (nothing written).
    if "1234567890BNOR_0" not in by_sub:
        print("\n  FAIL  no BNOR_0 (boot0) item -> updater aborts at step 4 "
              "('Hal_malloc Fail'), NOTHING written. Add --boot0.")
        print("\nSIMULATION FAILED"); sys.exit(1)
    b0 = img.read(by_sub["1234567890BNOR_0"])
    installs_boot0 = False
    flash_b0 = bytes(nor[0:0xC000])
    if b0 == flash_b0:
        print("boot0 (BNOR_0): matches flash -> 'Boot0 nothing change', skip (FEL window safe)")
    elif kind(b0) == "own":
        # Our own boot0 (tools/fel/boot0): written verbatim (erase, write, read back).
        print("boot0 (BNOR_0): our own boot0 (HUB0) -> updater writes it at 0x0 (the install)")
        nor[0:len(b0)] = b0
        installs_boot0 = True
    elif kind(flash_b0) == "stock" and kind(b0, flash_b0) == "patched":
        # This unit's own boot0 plus our FEL window and selector (bootsel/mkboot0.py).
        print("boot0 (BNOR_0): this flash's stock boot0 + our selector -> updater writes it at 0x0 (the install)")
        nor[0:len(b0)] = b0
        installs_boot0 = True
    else:
        # The handler would WRITE this boot0 to 0x0. Model it, and flag it loudly.
        print("  WARN  boot0 (BNOR_0) DIFFERS from flash -> updater WOULD WRITE boot0 at 0x0")
        nor[0:len(b0)] = b0

    # Build the partition map the updater uses: our image's MBR, keyed by name.
    parts = {p.name: p for p in su.parse_mbr(img.read(by_sub["1234567890___MBR"]))}
    print("partition table in image (name -> phys start..end):")
    for p in parts.values():
        s = (p.start_sector << 9) + su.RESERVE
        e = s + (p.len_sectors << 9) if p.len_sectors else N
        print(f"    {p.name:10s} {s:#09x}..{e:#09x}")
    print()

    dl = su.parse_dlinfo(img.read(by_sub["1234567890DLINFO"]))
    touched = []
    ok = True
    for e in dl:
        part = parts.get(e.name)
        if part is None:
            print(f"  FAIL  {e.name}: no MBR partition of that name -> updater would STALL (0%)")
            ok = False; continue
        phys = (part.start_sector << 9) + su.RESERVE       # from the PARTITION, by name
        erase = (part.len_sectors << 9) if part.len_sectors else (N - phys)
        item = by_sub.get(e.dl_file)
        if item is None:
            print(f"  FAIL  {e.name}: image has no data item {e.dl_file!r}"); ok = False; continue
        data = img.read(item)
        if len(data) > erase:
            print(f"  FAIL  {e.name}: data {len(data):#x} > partition {erase:#x}"); ok = False; continue
        nor[phys:phys+erase] = b"\xff" * erase
        nor[phys:phys+len(data)] = data
        touched.append((phys, phys+erase, e.name, len(data)))
        got = su.word_sum32(data)
        want = struct.unpack("<I", img.read(by_sub[e.vf_file])[:4])[0] if e.vf_file in by_sub else None
        vok = (want is None) or (got == want)
        ok = ok and vok
        print(f"  {'OK ' if vok else 'FAIL'}  {e.name:6s} -> part start {phys:#09x}, write {len(data):>8,} B "
              f"(erase {erase:#x})  wordsum {got:#010x}{'' if want is None else (' == V' if vok else f' != V {want:#010x}')}")

    print()
    for phys, name, magic in ((0x120000, "stage1", b"HUFW"), (0xD20000, "stage2", b"HUS2")):
        got = bytes(nor[phys:phys+4]); good = got == magic; ok = ok and good
        print(f"  {'OK ' if good else 'FAIL'}  {name} magic at {phys:#08x}: {got!r}")

    print()
    if installs_boot0:
        touched.append((0, len(b0)))
        good = bytes(nor[0:len(b0)]) == b0; ok = ok and good
        print(f"  {'OK ' if good else 'FAIL'}  the new boot0 at 0x0 ({len(b0):#x} bytes)")
    def covered(i): return any(a <= i < b for a, b, *_ in touched)
    changed_outside = [i for i in range(N) if nor[i] != orig[i] and not covered(i)]
    if changed_outside:
        ok = False
        print(f"  FAIL  {len(changed_outside)} bytes changed OUTSIDE our write windows, first @ {changed_outside[0]:#x}")
    else:
        print(f"  OK   nothing outside our write windows changed")
    # Prove the things we must not disturb are intact (MINFS files end at 0xD1D8E9).
    keep = [("melis/uboot", 0x10000, 0x120000), ("MINFS files", 0x130000, 0xD1D8E9)]
    if not installs_boot0:
        keep.insert(0, ("boot0", 0x0, 0xC000))
    keep.append(("boot0 data area", 0xC000, 0x10000))
    for lbl, lo, hi in keep:
        same = nor[lo:hi] == orig[lo:hi]; ok = ok and same
        print(f"  {'OK ' if same else 'FAIL'}  {lbl} ({lo:#x}..{hi:#x}) preserved")

    print("\nSIMULATION PASSED" if ok else "\nSIMULATION FAILED")
    sys.exit(0 if ok else 1)

if __name__ == "__main__":
    main()
