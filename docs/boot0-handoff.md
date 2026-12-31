# How stock boot0 starts Melis

What the stock boot0 (`boot0_nor.fex`, 48 KB at NOR `0x0`) does between power-on
and jumping into the stock firmware. A replacement bootloader has to do the same
things for stock to boot as it does today. Worked out from the disassembly
(static, 2026-12-08). Addresses are in boot0's SRAM image, which the boot ROM
loads at `0x20000`.

This is the Allwinner "toc1" boot0 used across the D1/F133 family, so the
structure matches Allwinner's SPL sources. Only the parts this firmware uses are
described.

## Sequence

| Step | Where | What |
|---|---|---|
| 1 | `0x203c8` | Interrupts off, T-Head cache setup (`mxstatus`, `mcor`), stack at `0x48000`, clear `.bss`, `main` |
| 2 | `0x28c14` → `0x24834` | UART3 set up from the header's `uart_port`/`uart_ctrl`, banner "HELLO! BOOT0 is starting!". **Melis depends on this**, see [below](#the-console-uart) |
| 3a | `0x28c42` → `0x204ce` | Board init (corrected 2026-12-30: this isn't a FEL check). Accepts chip types `0x7400` and `0x5c00` (SID `0x03006200`, low 16 bits), then voltage and codec trims and the clocks (`0x205fe`) |
| 3b | `0x28c48`–`0x28c66` | "Reboot into FEL" check (RTC GP2). On a hit: AHB, APB0 and the CPU back to 24 MHz (`0x209f2`), a 10 ms wait, then the boot ROM's FEL entry (`0x20`) |
| 4 | `0x28c80` | JTAG pins if `enable_jtag` (off on this unit) |
| 5 | `0x28cc6` | DRAM init with the header's `dram_para` (`0x20038`, 32 words). Returns the size in MB (the F133 has 64 MB in the package) |
| 6 | `0x28d24` | T-Head CSRs for DRAM-backed running: `mhcr` (`0x7c1`) = `0x11fb`, `mxstatus` (`0x7c0`) \|= `0x638000`, `mhint` (`0x7c5`) = `0x16e30c`, `mcor` (`0x7c2`) = `0x70013` |
| 7 | `0x28d30` | Clear `0x40800000`–`0x41800000` (16 MB) |
| 8 | `0x28d3c` → `0x28468` | Load the boot package (below) to `0x41000000` |
| 9 | `0x28d50` → `0x28590` | Walk its items, unpack and place them |
| 10 | `0x28daa`–`0x28e1a` | "Jump to second Boot.", then "jump to rtos": `jr` to the Melis entry with `a0` = the entry address |

Our selector patch (`tools/fel/bootsel`) hooks step 8, so steps 1–7 are always
stock's own.

## The boot package (NOR `0x10000`)

A "toc1" container ("sunxi-package"), read with boot0's own SPI-NOR driver:

1. Read one 512-byte sector at `0x10000` to `0x41000000`.
2. Check the magic at `+16`: `0x89119800`. Size at `+36` (`0x110000`, the whole
   `bootA` area up to `0x120000`), item count at `+32`.
3. Read the whole package to `0x41000000`.

Items start at `+64`, 368 bytes each: name (64 bytes, NUL-padded), then data
offset at `+64` and length at `+68` (both relative to the package start).
On this unit:

| # | Name | Offset | Length | Handling |
|---|---|---|---|---|
| 0 | `melis-lzma` | `0x400` | `0xfef76` | LZMA ("alone" format: 5-byte properties, 8-byte size `-1`) unpacked to `0x40000000`; entry = `0x40000000` |
| 1 | `melis-config` | `0xff400` | `0xe800` | The item's length (4 bytes) written to `0x43000000`, the data copied to `0x43000200` |

The unpacked image is 2,240,328 bytes. The same parser also handles `melis`
(uncompressed), `melis-gz`, `melis-lz4`, `rtos*`, `u-boot*`, `opensbi`, `dtb*`,
`logo`, `scp`, `optee` and `monitor`, none of which this firmware's package uses.

## The header record Melis checks

The unpacked Melis starts with an OpenSBI-style header: a jump at `+0`, the
string `opensbi` at `+4`, `CHKv1.0` at `+28`, and the run address
(`0x40000000`) at `+44`. When boot0 finds `opensbi` at `+4` (`0x28506`), it
copies **8 bytes from its own header at `0x200f0`** into Melis at `+36`.

Melis checks that record early (`0x4000ab18`):
- byte `+37`: a type in the high nibble (`0x5_`) and a count in the low;
- the half-word at `+38` must be `0x5741` (`"AW"`);
- the bytes from `+40` are compared with values derived from the chip's ID
  fuses (SID at `0x03006200` and `0x030062e0`).

On a mismatch it prints "hardware error 1/2/3" and fails. **So the record ties
the stock software to the expected chip family.** It's the same in every copy
of this boot0 we've seen (the bench unit's matches the vendor image), not
per-unit. A replacement bootloader that starts stock must put the same record
there.

**It's the chip type, not the unit (2026-12-30).** The check uses only the low 16
bits of the SID word, and stock's boot0 treats those same 16 bits as the chip
type (step 3a). So every `0x7400` unit on the same Melis has the same record.
Another Melis version can still differ: the table the check mixes in, and its
address, are part of that build.

## The console UART

Found in the disassembly and confirmed on the bench over FEL, 2026-12-30: the same
boot0 starts stock with UART3 on and hangs dark without it
([`session-a.md`](session-a.md)).

Melis's early console doesn't set a UART up, it looks for one boot0 left on:

- `0x40003d06` reads the UART clock-gate register (`0x0200190C`) and takes the
  first of UART0–5 whose bit is set.
- **If none is set** the index becomes −1 and the base comes out as `0x024FFC00`,
  which isn't a UART.
- The character output (`0x40007654`) waits for bit 1 of the status register
  (base + `0x7C`), **with no timeout**.

So a boot0 that leaves every UART off hangs Melis, dark, presumably at its first
printed character. Ours did until 2026-12-30: that was the 2026-12-09 hang. `uart3_init()` in `tools/fel/boot0/main.c` now does what
stock's does (divisor 13 = 115200 baud). That PB6/PB7 go nowhere on this board
doesn't matter: the UART only has to be running.

## Steps ours still leaves out

From the same disassembly. Stock starts without them (radio and Settings checked):

- `0x205d0`: a voltage trim from SID `+0x18` into `0x03000150` bits 7:0.
- `0x20636`–`0x206b2`: audio codec reset, then its bandgap trim (`0x02030348`)
  from SID `+0x28`.
- `0x206ba`: bits in an RTC-block register, `0x070901F4`.
- The return to 24 MHz before entering FEL (step 3b). A suspect for our FEL window
  not showing up on USB when started from the flash.

**Don't copy `0x205a4`.** It checks bits in SID `+0x1C` and, if they aren't set,
calls what looks like the fuse-*programming* routine. Fuses can't be undone.

## What Melis takes from boot0, and what it doesn't

- **Registers:** only `a0` (= the entry address; OpenSBI's `fw_jump` entry keeps
  it as the "boot hart" argument and then reads `mhartid` itself). `a1` is left
  over from a `printf` in stock; a replacement should pass `0` (OpenSBI reads `a1`
  as a device-tree address when it's non-zero).
- **Memory:** the unpacked image at `0x40000000`, `melis-config` at
  `0x43000000`/`0x43000200`, the header record above, and the cleared 16 MB at
  `0x40800000`.
- **A running UART:** any of UART0–5 with its clock gate open (above).
- **Not used:** a search of the Melis code found no reads of boot0's SRAM
  header (`0x20000`–`0x20300`), so it doesn't pick up `dram_para`, storage or
  UART settings from there. Its references to `0x20000` are constants (an SRAM
  size in the PMP table, an `mstatus` bit).
- **DRAM:** set up by boot0 and left running. (Not yet checked whether Melis
  touches the DRAM controller again.)

## DRAM parameters

From the header (`0x20038`), DDR2 at 528 MHz:

| Field | Value | Field | Value |
|---|---|---|---|
| `dram_clk` | 528 | `dram_tpr0` | `0x00471992` |
| `dram_type` | 2 (DDR2) | `dram_tpr1` | `0x0131a10c` |
| `dram_zq` | `0x007b7bf9` | `dram_tpr2` | `0x00057041` |
| `dram_odt_en` | 0 | `dram_tpr3` | `0xb4787896` |
| `dram_para1` | `0x000000d2` | `dram_tpr5` | `0x48484848` |
| `dram_para2` | 0 | `dram_tpr6` | `0x00000048` |
| `dram_mr0` | `0x00000e73` | `dram_tpr7` | `0x1621121e` |
| `dram_mr1` | 2 | `dram_tpr11` | `0x00030010` |
| `dram_mr2`, `mr3` | 0 | `dram_tpr12` | `0x00000035` |
| | | `dram_tpr13` | `0x34000000` |

These are close to xfel's built-in F133 DDR2 set (same `zq`, `mr0`, `tpr0`,
`tpr1`, `tpr3`, `tpr5`, `tpr6`), which is what `xfel ddr f133` has been using
on the bench since 2026-11-26. The DRAM is inside the F133 package, so they're
a property of the chip, not the board.

## How the stock updater writes boot0

The USB updater (`/mod/update.mod`, `Sunxi_Update_Boot0`) takes the image's
boot0 item (`BNOR_0`) as it is: it compares the item's additive sum with the
flash's, and if they differ it erases the area, writes the item, reads it back
and compares again. It doesn't patch anything into it (no DRAM parameters, no
checksum fix-up), so a replacement goes in byte for byte. A 48 KB item covers
exactly stock's boot0 area.

## What a replacement needs

1. A valid `eGON.BT0` header (magic, additive checksum, length) so the boot ROM
   runs it from NOR.
2. Clocks, then DRAM init with the parameters above.
3. Its own choice of what to start: ours (`HUFW` at `0x120000`, as the selector
   does today) or stock.
4. For stock: UART3 on (step 2), then steps 6–10 above. Read the package, unpack `melis-lzma` to
   `0x40000000`, place `melis-config`, write the header record, flush the caches
   and jump with `a0 = 0x40000000`, `a1 = 0`.

Our replacement: [`tools/fel/boot0`](../tools/fel/boot0/README.md).

Unknowns to settle on the bench (all testable over FEL, without writing the
flash):
- whether Melis depends on clock settings boot0 made that a replacement sets
  differently;
- whether anything else in SRAM matters once Melis runs.
