# webflash — an "all our own bits" USB-update image for the W022

> **2026-12-30: installing from a stick works, with `graft.py`.** It puts our parts
> inside the user's own `LTTF133.img`. Images in our own container (`mkupdate.py`, and
> `mkinstall.py`, which still uses it) are accepted but **write nothing**, on exact
> stock too. The conclusions below that blame the converted unit are wrong.

The stock JOY-W022 auto-updates from a FAT32 stick containing
`Update/LTTF133.img`: insert, wait ~2 min, it reboots. That updater is
Allwinner's standard sunxi-sprite (`/mod/update.mod`), invoked by the stock app
when it finds the file. We can't replace the updater, but we fully control what
goes in the image — and we can make an image that contains **only our own
bytes** which the stock updater **accepts and launches its flasher on**. That
would let the web app ship a small, inspectable package instead of asking people
to get a vendor image.

Status (see the bench history at the bottom): the format is fully reverse-
engineered and byte-exact, and stock firmware accepts our image and starts the
flash — but on our one bench unit (which we had already converted to our own
firmware) the updater's **write never lands**, even for a vendor-exact control
image. The remaining blocker is below the updater, in that converted unit's
runtime, and is most likely absent on a pristine stock unit. **Not yet confirmed
end-to-end on hardware.**

This directory builds and (offline) tests the image. **Nothing here touches
hardware or flashes anything** — it only reads the stock dump and writes an
image file. Flashing is a separate, explicit, OK-gated step.

## Why it's possible (all verified against `stock/LTTF133.img`)

The on-device updater does **no signature, hash, or encryption** — only:
- the 8-byte `IMAGEWTY` magic,
- a CRC32 over the download map and the MBR,
- the GPT signature,
- a 4-byte additive **word-sum** per partition (the `V*` items).

And it's **self-describing**: the list of what to write and where comes from a
`DLINFO` download map *inside the image*, which we author. A soft version gate
(`check_img`) is bypassed when the image's `version.fex` is the ASCII string
`force_update`; the flash routine never re-checks.

So a minimal image can carry just our pieces, mapped straight into the unused
NOR gaps:

| piece | IMAGEWTY item | physical NOR | sits inside |
|---|---|---|---|
| stage one (`HUFW`) | `stage1.fw` | `0x120000` | the blank gap in `bootA` |
| stage two (`HUS2`) | `stage2.s2` | `0xD20000` | the unused tail of `ROOTFS` |

Logical→physical mapping on this unit: `phys = (sector << 9) + 0xC000`
(`0xC000` is the boot0 reserve). We do **not** ship or modify boot0; installing
the selector is a first-run step in our own firmware, so no vendor bytes are
ever redistributed.

## One command: `mkinstall.py` (untested on hardware)

```sh
python3 tools/webflash/mkinstall.py <LTTF133.img from the manufacturer>
```

It checks that this firmware version leaves the areas we use empty, builds
everything, simulates the updater, and writes two stick folders under
`build/install/`: **`install/`** (boot0, stage one, stage two) and
**`uninstall/`** (your image, unchanged: the full return to stock, bootloader
included).

`--boot0` picks the boot0:

| | What it is | State |
|---|---|---|
| `patched` (default) | the stock boot0 from **your** image plus our FEL window and selector (`tools/fel/bootsel`) | every fallback tested on the bench |
| `own` | our own boot0 (`tools/fel/boot0`) | experimental: no working FEL window, hasn't started stock |

Both contain vendor code, so the sticks are for your own unit. We publish the
tool, not the images. The simulator accepts a patched boot0 only if it differs
from that flash's stock boot0 in exactly the places the patch is meant to change.

Not yet tested: uninstalling (stock started once through the selector, then a
stock stick). On 2026-12-02 stick writes failed on
the converted bench unit; entry 5 finds out whether that was the conversion.

The first boots after the install copy the whole flash to the stick still in
the port, as `FLASH00.BIN` (bench queue entry 7; Settings → Back up to USB
does it any time). Keep it: it holds the unit's own data, which no update
image has.

## The install image, by hand

Give `mkupdate.py` our own boot0 (`tools/fel/boot0/boot0.img`) as `--boot0`
and the image becomes the install: the updater writes our boot0 (the picker)
at `0x0` and our two stages into the gaps. Stock's kernel, apps and `UDISK`
aren't touched. `sim_flash.py` recognises our boot0 (`HUB0`) and checks
exactly that:

```sh
make -C tools/fel/boot0
python3 tools/webflash/mkupdate.py --stage1 tools/fel/dram/stage1.fw \
    --stage2 tools/fel/dram/app2.s2 --boot0 tools/fel/boot0/boot0.img \
    -o build/webflash/install/Update/LTTF133.img
python3 tools/webflash/sim_flash.py build/webflash/install/Update/LTTF133.img stock/nor/after.bin
```

**Don't put this on a stick yet.** Stick writes haven't been shown to land (bench
entry 5), and our own boot0 isn't recoverable without the clip.

## Files

- `sunxi_update.py` — the format library: CRC32, the `V*` word-sum, and
  build/parse for DLINFO, the sunxi MBR, and the IMAGEWTY container. The
  docstring documents every field offset.
- `validate_against_stock.py` — proves the library is right: regenerates the
  stock image's DLINFO, MBR, and `V*` checksums and asserts they match
  **byte-for-byte**. Run it after any change here.
- `mkupdate.py` — builds the minimal `LTTF133.img` from `stage1.fw` + `app2.s2`.
- `boot0_kind.py` — tells a stock, patched and own boot0 apart, and rejects ones the
  boot ROM would not start or that differ from stock where they shouldn't.
- `sim_flash.py` — replays the documented updater loop against a **copy** of a
  real NOR dump and checks our two regions (and only those) change, with the
  vendor blobs preserved.

## Use

```sh
python3 tools/webflash/validate_against_stock.py          # format sanity (byte-exact)
python3 tools/webflash/mkupdate.py \
    --stage1 tools/fel/dram/stage1.fw \
    --stage2 tools/fel/dram/app2.s2 \
    -o build/webflash/LTTF133.img
python3 tools/webflash/sim_flash.py build/webflash/LTTF133.img stock/nor/dump1.bin
```

The simulator currently reports: stage1 at `0x120000`, stage2 at `0xD20000`,
both word-sums verify, and boot0 / melis / the MINFS data partition are all
preserved.

## How the write address is chosen

The write start LBA is the **partition's start sector, looked up by the DLINFO
entry's NAME** in the MBR→GPT table (verified by disassembly of `NormalPart` in
`update.mod`). The entry's own address field is ignored. A name with no matching
partition hits `Sunxi_Get_GptPart_info Fail!` and bails — that was bench
attempt 1 ("APP Update 0%", spun forever). So to target a physical offset you
need a partition that starts there; the DLINFO entry names must match names in
the image's `___MBR` item.

## Bench history and current blocker (2026-12-01 → 02)

Five USB flashes, full 16 MB backup + FEL recovery ready throughout, nothing
damaged. See `docs/devlog.md` (2026-12-02) for the full account. Short version:

- Attempt 1 (names matched no partition) spun at 0%. Attempts 2–4 (a 5-partition
  table carving our gaps out of the unused tails of `bootA`/`ROOTFS`; variants
  with a boot0 item and a `UDISK` entry) each completed in ~4–5 s and wrote
  **nothing**.
- Three RE passes then showed our image is *correct*: `update.mod` accepts it,
  and the app (`/apps/init.axf`) passes it (file-exists + the `force_update`
  gate) and **launches the real flasher** — the `Config.ini` copy we saw land in
  `UDISK` is the app's own `UpdateConfig`, which runs only after that gate passes.
- **The control (attempt 5):** a *vendor-exact* image (the vendor's own
  melis+rootfs, item names, and DLINFO), keeping our boot0. It also wrote nothing
  in ~4–5 s. `HUFW`/`HUS2` were untouched; `ROOTFS` wasn't even erased.

So the blocker is **not the image**. Stock firmware accepts it and starts the
flash; the runtime **write path doesn't execute on this unit** — which had been
converted to our firmware (patched boot0 + stage1/stage2). The USB updater
worked here when the unit was pure stock, so the fault is most plausibly in the
converted unit's runtime, not the deliverable.

## Open hypotheses / where a contributor could help

1. **Most likely:** our boot0 conversion broke this unit's USB-flash path; a
   pristine stock unit still flashes. Test: clip-restore to stock, re-run the
   vendor-exact control, then our image.
2. The NOR write/erase primitive no-ops unless the *running* `storage_type == 3`
   (stock config says 3; confirm at runtime).
3. The kernel `/dev/spinor` device may be bounded by the boot-time partition map
   — but that wouldn't explain the in-layout writes failing too.
4. **Serial console** (UART PB6/PB7; `bPrintLog=1` in the config) would print the
   updater's own log and the exact reason — the definitive next instrument.

Everything the updater actually checks (magic, CRCs, word-sums, version gate) is
reproduced exactly against the stock image (`validate_against_stock.py`).
