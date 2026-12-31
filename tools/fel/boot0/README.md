# Our own boot0: a firmware picker that replaces stock's bootloader

**Status (2026-12-30): experimental.** It cold-boots our firmware from the flash
(2026-12-09) and starts stock over FEL (2026-12-30); starting stock from the flash
isn't tested yet. Its FEL window doesn't show up on USB, so once it's on the flash
only the clip gets you back. Bench record: [`docs/session-a.md`](../../../docs/session-a.md).
For an install, use the patched stock boot0 (`../bootsel`), whose
fallbacks are all proven. Everything below can be tried over FEL **without writing the flash**.

Stock boot0 (the first 48 KB of the NOR flash) is the only vendor code the
stick install has to replace: the stock updater won't take an image without a
boot0 item, and we can't ship the vendor's. This is our own, built from open
sources, that does what stock's did (`docs/boot0-handoff.md`) and then picks:

1. **FEL window.** The first pass after power-up arms the watchdog for 3 s and
   enters the boot ROM's FEL mode, as the patched stock boot0 does today, so
   `tools/fel/fel-catch.sh` can always get in. Nobody catches it: the watchdog
   resets the chip, boot0 runs again and carries on. Stock's own "reboot into
   FEL" request (RTC GP2) is honoured too.
2. **Clocks and DRAM.** CPU 1008 MHz, PLL_PERI0, buses (port of xfel's F133
   code), then DDR2 with the unit's parameters (the vendor's DRAM code, see
   "Third-party code").
3. **Pick**, with the selector's rules (`../bootsel/fwboot.h`): ours (`HUFW` at
   `0x120000`, watchdog 8 s, GP5 `TRYING`) unless our last start hung, the
   firmware asked for stock once (GP5 `STOCK1`), or there's no valid image.
   Same contract as today, so `stage1`/`stage2` don't change.
4. **Stock:** read the boot package at `0x10000`, unpack `melis-lzma` to
   `0x40000000`, place `melis-config` at `0x43000000`/`0x43000200`, write the
   header record, switch UART3 on (Melis hangs without one), jump.

If DRAM fails or nothing can start, it waits in FEL (watchdog off) rather than
hanging, so the unit stays recoverable over USB.

## Building

```sh
make -C tools/fel/boot0                                    # -> boot0.bin (FEL tests), boot0.img (48 KB NOR area)
tools/fel/boot0/test/run_host.sh stock/nor/after.bin       # LZMA settings vs Python, on the Mac
```

`run_host.sh` unpacks the stock package's Melis with the same decoder and
settings boot0 uses and compares it with Python's `lzma` (checked 2026-12-08:
2,240,328 bytes, identical).

## Trying it over FEL (no flash writes)

From a fresh catch (`fel-catch.sh`, power on), **without** `xfel ddr` (boot0
must bring DRAM up itself):

```sh
tools/fel/boot0-try.sh test    # clocks, DRAM, read + unpack stock, return; prints the log
tools/fel/boot0-try.sh stock   # the same, then start stock (USB drops; watch the screen)
tools/fel/boot0-try.sh stock-nouart   # the same with no UART on: should hang
tools/fel/boot0-try.sh ours    # start our firmware from the flash, as the picker would
tools/fel/boot0-try.sh pick    # the power-up decision without the FEL window
tools/fel/boot0-try.sh log     # the last run's log (kept in SRAM at 0x27000)
```

## Layout

| Address | What |
|---|---|
| `0x20000` | `eGON.BT0` header (the boot ROM checks magic, checksum, length) |
| `0x20028` | `HUB0boot`, then `0x20030` magic `HUB0`, version |
| `0x20038` | `boot0_args`: 0 = power-up; a FEL test writes its mode here |
| `0x20040` | `fel_entry`: for `xfel exec`, returns to FEL |
| `0x20000`–`0x27000` | code, data, `.bss` (24 KB used) |
| `0x27000`–`0x28000` | log (`FLOG`, readable with `xfel read`) |

All of it stays below `0x28000`, the area xfel's own payloads use, so a test
run can't disturb the boot ROM's FEL state. At power-up the stack is at
`0x48000`, as stock's.

## The header record

Stock Melis checks an 8-byte record that stock boot0 copies from its own header
(`docs/boot0-handoff.md`). Our boot0 has to provide the same bytes or stock won't
start. **We now derive them at runtime** (`derive_record()` in `main.c`): the record
is a function of the chip's SID fuse (`0x03006200`) and a 16-byte rodata buffer in
the unpacked Melis — so the
record needs no manufacturer IMG (see `docs/standalone-install-tests.md`, "U1
cracked"). `mkrecord.py`/`record.h` still work, now only to cross-check the
derivation against your unit's stock boot0; `.gitignore` keeps `record.h` out.

## Third-party code

| Path | From | License |
|---|---|---|
| `third_party/dram/mctl_hal.S` (**not in git**) | The vendor's DRAM code, copied from a local xfel checkout; what the build uses, through `dram_hal.c` | vendor, no license stated: **don't publish the built `boot0.bin`/`boot0.img`** |
| `third_party/dram/dram_sun20i_d1.*` (not used in the build: fails on this board) | U-Boot `drivers/ram/sunxi/dram_sun20i_d1.{c,h}` (master, 2026-12-08); board parameters and includes changed | GPL-2.0+ |
| `third_party/lzma/` | U-Boot `lib/lzma` (Igor Pavlov's LZMA SDK decoder); U-Boot's `schedule()` calls removed | public domain |
| `clock.c` | port of xfel `payloads/d1_f133/f133-ddr/source/sys-clock.c` | MIT |

The repository stays MIT apart from the U-Boot files above, which are GPL-2.0+.
Making the U-Boot driver work here would make the binary publishable again.
