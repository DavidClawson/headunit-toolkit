#!/usr/bin/env python3
"""mkupdate.py — build an "all our own bits" USB-update image for the W022.

Produces an IMAGEWTY (LTTF133.img) the stock updater will accept, containing
ONLY our own firmware pieces — no vendor partitions. It drops our boot pieces
into the unused NOR gaps:

    stage one (HUFW)  -> phys 0x120000  (inside the 'bootA' region, a blank gap)
    stage two (HUS2)  -> phys 0xD20000  (inside 'ROOTFS', the unused MINFS tail)

Its boot0 item is either the unit's current boot0 (the updater then skips it:
the bench test, docs/bench-queue.md entry 5) or one that installs the picker,
written verbatim: the user's stock boot0 with our selector patched in
(tools/fel/bootsel/mkboot0.py) or our own (tools/fel/boot0/boot0.img). Both of
those contain vendor code, so images carrying them stay on the user's computer.

    python3 tools/webflash/mkupdate.py \
        --stage1 tools/fel/dram/stage1.fw \
        --stage2 tools/fel/dram/app2.s2 \
        -o build/webflash/LTTF133.img

Read-only w.r.t. hardware: this only writes an image file. Flashing is a
separate, explicit, OK-gated step.
"""
import argparse, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.getcwd())      # so `headunit` resolves when run from repo root
import sunxi_update as su
from boot0_kind import kind

# Physical NOR targets for our pieces, and how much to erase around each.
STAGE1_PHYS = 0x120000
STAGE1_ERASE = 0xF000          # program area; leaves the 0x12F000 settings sector
STAGE2_PHYS = 0xD20000
STAGE2_ERASE = 0x200000        # the 0xD20000..0xF20000 stage-two region


def round_sectors(nbytes: int) -> int:
    return (nbytes + su.SECTOR - 1) // su.SECTOR


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--stage1", required=True, help="HUFW image for 0x120000")
    p.add_argument("--stage2", required=True, help="HUS2 image for 0xD20000")
    p.add_argument("--boot0", required=True,
                   help="boot0 image (BNOR_0 item). The updater processes Boot0 FIRST and "
                        "aborts the whole update if the item is missing (malloc(0)=NULL). "
                        "Pass the unit's CURRENT boot0 so the handler sees 'nothing change' "
                        "and skips the write, leaving the boot0/FEL window untouched.")
    p.add_argument("--stock", default="stock/LTTF133.img",
                   help="(unused now; kept for compatibility)")
    p.add_argument("-o", "--out", required=True)
    a = p.parse_args()

    s1 = open(a.stage1, "rb").read()
    s2 = open(a.stage2, "rb").read()
    b0 = open(a.boot0, "rb").read()
    if s1[:4] != b"HUFW":
        sys.exit(f"{a.stage1}: not a HUFW image")
    if s2[:4] != b"HUS2":
        sys.exit(f"{a.stage2}: not a HUS2 image")
    if b0[4:12] != b"eGON.BT0":
        sys.exit(f"{a.boot0}: not a boot0 image (no eGON.BT0 header)")
    if len(b0) != 0xC000:
        sys.exit(f"{a.boot0}: expected 0xC000 (48 KB), got {len(b0):#x}")
    k = kind(b0)
    if k is None:
        sys.exit(f"{a.boot0}: bad eGON length or checksum: the boot ROM would not start it")
    print("boot0 item: " + {
        "own": "our own boot0 (HUB0): this image INSTALLS the picker. It links vendor DRAM code: don't publish it",
        "patched": "stock boot0 + our selector: this image INSTALLS the picker. Vendor code: don't publish it",
        "stock": "a stock boot0: the updater skips it if it matches the unit's"}[k])

    items = []
    # Version gate bypass.
    items.append(su.Item("12345678", "1234567890___VER", "version.fex", b"force_update\0"))

    # Boot0 item: REQUIRED. The worker's step 4 (Boot0) runs before the GPT write
    # and the payload writes; a missing BNOR_0 item makes it malloc(0)->NULL and
    # abort the whole update ("Hal_malloc Fail"). With the unit's current boot0
    # the add-sum compare matches flash -> "Boot0 nothing change" -> skipped.
    # With our own boot0 it differs -> erase, write, read back (docs/boot0-handoff.md).
    items.append(su.Item("12345678", "1234567890BNOR_0", "boot0.fex", b0))

    # Our two payloads + their verify words (LE u32 word sum).
    items.append(su.Item("RFSFAT16", "HUFW_STAGE1_0000", "stage1.fw", s1))
    items.append(su.Item("RFSFAT16", "VHUFW_STAGE1_000", "Vstage1.fw",
                         struct.pack("<I", su.word_sum32(s1))))
    items.append(su.Item("RFSFAT16", "HUFW_STAGE2_0000", "stage2.s2", s2))
    items.append(su.Item("RFSFAT16", "VHUFW_STAGE2_000", "Vstage2.s2",
                         struct.pack("<I", su.word_sum32(s2))))

    # The updater writes each download entry at the START of the MBR partition
    # whose NAME matches entry.name (the entry's own addr is ignored — verified
    # by disassembly). So we carve our two gaps out of the UNUSED TAILS of bootA
    # and ROOTFS as their own named partitions. This is a contiguous split: no
    # existing partition's start moves, melis stays at bootA's start, and every
    # MINFS file (which end at 0xD1D8E9, below 0xD20000) stays inside ROOTFS.
    #   bootA   0x10000 ..0x120000   melis + uboot (start unchanged)
    #   HUFW1   0x120000..0x130000   our stage one
    #   ROOTFS  0x130000..0xD20000   MINFS (files end at 0xD1D8E9)
    #   HUFW2   0xD20000..0xF20000   our stage two
    #   UDISK   0xF20000..end        user data (unchanged)
    def part(name, lo, hi, **kw):
        return su.MbrPart(name, su.sector_for(lo),
                          0 if hi is None else (hi - lo) // su.SECTOR, **kw)
    mbr = su.build_mbr([
        part("bootA", 0x10000, 0x120000),
        part("HUFW1", STAGE1_PHYS, 0x130000),
        part("ROOTFS", 0x130000, STAGE2_PHYS),
        part("HUFW2", STAGE2_PHYS, 0xF20000),
        part("UDISK", 0xF20000, None, user_type=0x8000, tail=struct.pack("<I", 0x8000)),
    ])
    items.append(su.Item("12345678", "1234567890___MBR", "sunxi_mbr_nor.fex", mbr))

    # Download map: entry.name selects the partition (address + erase length);
    # dl_file selects the data item; vf_file the verify word. addr/len here are
    # ignored by the updater but kept consistent for our own tools/sim.
    dl = [
        su.DlEntry("HUFW1", su.sector_for(STAGE1_PHYS), (0x130000 - STAGE1_PHYS) // su.SECTOR,
                   "HUFW_STAGE1_0000", "VHUFW_STAGE1_000"),
        su.DlEntry("HUFW2", su.sector_for(STAGE2_PHYS), (0xF20000 - STAGE2_PHYS) // su.SECTOR,
                   "HUFW_STAGE2_0000", "VHUFW_STAGE2_000"),
    ]
    items.append(su.Item("12345678", "1234567890DLINFO", "dlinfo.fex", su.build_dlinfo(dl)))

    img = su.build_imagewty(items)
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    open(a.out, "wb").write(img)

    print(f"wrote {a.out}  ({len(img):,} bytes, {len(items)} items)")
    for it in items:
        print(f"  {it.sub_type:18s} {it.name:16s} {len(it.data):>10,} B")
    print(f"\nstage1 word-sum {su.word_sum32(s1):#010x}  -> {STAGE1_PHYS:#x}")
    print(f"stage2 word-sum {su.word_sum32(s2):#010x}  -> {STAGE2_PHYS:#x}")


if __name__ == "__main__":
    main()
