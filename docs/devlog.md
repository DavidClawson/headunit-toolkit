# Dev log

Dated, honest notes from real work on the bench — what we tried, what worked,
what didn't, and the lessons. Newest entries first. Nothing here is firmware;
it's reverse-engineering facts and test results from a unit we own.

---

## 2026-11-26 (night) — front-panel keys come from the MCU

- No F133 GPIO or key-ADC activity for any button (after opening the reset
  "I/O disabled" pins as inputs; in that state DAT always reads 0, which hid
  pins from the first watch).
- The MCU sends `02 81 B2 06 00 KK 00 00 00 00 XOR` per press on UART1 at
  115200: knob push `01`, knob CW `04`, CCW `05`, phone `06`. Decoded the app's
  `KK` → key-ID table. Home produced nothing anywhere in FEL.
- Touch didn't register in this session (GT911 answers on I2C); not chased.
- **First transmit to the MCU:** `A0` from FEL got a full handshake back,
  including its firmware string `AB5301_20260106_2125` (the MCU is a Bluetrum
  AB5301) and BT status lines (name `MMCAR BT`). It then pings `B2 CE` every 3 s,
  and ~2.5 min later the F133 was reset, apparently for not answering. Home
  still sent nothing; also not on PF0–PF6 or PC0–PC1.
- My mistake along the way: running two xfel tools at once makes both report
  "No FEL device found", which looked like the unit had reset. It hadn't.

---

## 2026-11-26 (late) — FEL without the clip: a watchdog-guarded window in boot0

- **Stock boot0 already has a "jump to FEL" path** (RTC GP2 = `0x5AA5A55A`,
  set by the Melis debug-shell `reboot efex`), but nothing reachable sets it.
- **Patch:** a 194-byte stub in boot0's padding makes every boot enter FEL with
  the watchdog armed (3 s) and an RTC GP3 "window used" flag set. If the Mac
  (`fel-catch.sh`) disarms it, the unit stays in FEL; otherwise the reset
  boots stock. Written over USB with `xfel spinor write`, verified by readback.
- **Snag 1:** the boot ROM's FEL entry disarms the watchdog itself, so the
  first version sat in FEL forever. Fix: enter the boot ROM just past that
  write, after repeating its CPU setup.
- **Snag 2 (my bug):** felrun's "DRAM ready" marker at `0x44F80` sat inside the
  boot ROM's FEL stack (top `0x44FFC`) and hung FEL twice. Moved to `0x40FF0`.
- **Verified:** uncaught window → stock UI; 12 V power cycle → caught; DRAM
  memtest 0 errors; `fel-boot-stock.sh` → stock UI without a power cycle.
- Seen again: `mcycle`'s upper word jumping (5.9 GHz "rate" in `clock`).

---

## 2026-11-26 (evening) — DRAM up over FEL; a C program kit with FEL as the console

- **Debug UART is a dead end on this board:** PB6/PB7 (legs 17/18) appear to
  have no traces, and continuity probing found nothing connected to them.
- **DRAM:** `xfel ddr f133` (its parameter table matches `sys_config`
  `[dram_para]` field for field). `tools/fel/dram/memtest`: 62 MB, data bus,
  address, 0x55/0xAA patterns, **0 errors** in ~4.5 s, repeated across power-ups.
- **CPU clock after DRAM init: 1008 MHz** (xfel's payload raises PLL_CPU from 408).
- **`mcycle` is unreliable for timing here:** its upper word jumped by 5–7 × 2^32
  during DRAM-heavy runs (decoded from impossible timings: 34.3 s and 25.8 s
  reported for 4.5 s runs, and one 0.87 s loop reading as 26.6e9 cycles). A test
  that spun on it hung FEL once. Timing now uses the 24 MHz TIMER1, which agreed
  with the host clock to within rounding every time.
- **Kit:** `tools/fel/dram/` (start code that returns cleanly to FEL, `logf`,
  `udelay`, `ticks`) and `tools/fel/felrun.py` (DRAM init once per power-up,
  load, run, print the log). `clip-wait.sh` chimes when a reseated clip makes contact.

---

## 2026-11-26 — FEL over the front USB port works; clip-free recovery verified

- **Why:** hand-soldering to the 0.4 mm UART legs was doing more harm than good
  (bridges cleared with braid; unit boots again). New approach: a USB link to the
  SoC for bring-up, then a clean-sheet firmware with a watchdog fallback.
- **Entering FEL:** `tools/fel/fel-enter.sh` backed up the chip with the clip
  (two matching reads) and erased only the first 4 KB (boot0 header). Unit
  powered with the front USB port cabled to the Mac (VBUS cut).
- **Result:** `AWUSBFEX ID=0x00185900(D1/F133)` 9 s after power-on, so the front
  port reaches USB0 directly. `probe.bin` ran from SRAM at `0x40000` and returned
  to FEL twice (T-Head `mvendorid` `0x5b7`, hart 0, `misa` `0x8000000000b4112d`).
  `xfel spinor` reads the flash at about 400 KB/s.
- **Recovery without the clip:** boot0 header written back with
  `xfel spinor write`, full 16 MB read over USB matched the backup, unit booted
  normally.
- **Side note:** the pre-FEL backup differed from the 11-25 `after.bin` only
  from `0xf20000` up (UDISK settings), as expected after normal use.
- **Backlight lit from FEL** (second session, same day): `tools/fel/backlight.sh`
  drove PG15 (`lcd_bl_en`) and PD22 (PWM7) high as plain GPIOs; the screen lit
  and blinked on command. The `sys_config` `[lcd0]` pins are right, and no extra
  power rail was needed. First try used the wrong offset for PD_CFG2 (wrote
  PD_DRV1); fixed.
- **Hardware PWM dimming works:** `tools/fel/pwm-backlight.sh` opened the PWM
  bus clock (`0x020017AC`), set channel 7 to 24 MHz / 480 = 50 kHz active-high,
  switched PD22 to function 5, and swept the duty 0 → 100 → 0. The backlight
  dimmed smoothly. Register layout matches Linux `pwm-sun20i.c`, so the
  D1-family drivers can be reused for this board.
- **I2C + touch over FEL:** `tools/fel/i2c.c` (SRAM payload) + `i2c.py` (host).
  TWI3 (PG10/PG11) has the touch controller at `0x5d`: Goodix GT911, firmware
  `0x1060`, config 1024 × 600. Live touches read back correctly; the raw frame is
  landscape (x left→right, y top→bottom), so the 720 × 1280 panel is mounted
  sideways. TWI2 (PE12/PE13) has three more devices: `0x10`, `0x40`, `0x44`.
- **TWI2 identified:** `0x10` = Apple MFi auth coprocessor (`Config.ini`
  `carplayI2cName=/dev/twi2`, registers read zero), `0x40` = sound processor,
  write-only, likely ROHM BD3702 (app driver `CAudioBD3702`), `0x44` = Techpoint
  TP2850 reverse-camera decoder (chip ID `0x2850`, kernel driver `tp2804`).
  First guesses from addresses alone (QN8035 tuner, PT2312) were wrong, and an
  early read hit the wrong bus (tool defaulted to bus 3; `--bus` now required).
- **Tuner is on TWI1** (`radioI2cName=/dev/twi1`, PG14/PB04) and doesn't answer
  in FEL. Also `bHaveRds=0` in this unit's `Config.ini`.
- **App GPIO numbering traced** (`init.axf`): `SetGpioData` (`0xe91a4a54`) →
  `0xe9193016` splits the number as **`n / 100` = port, `n % 100` = pin**, and
  `0xe9192e74` fills Allwinner's `user_gpio_set_t` with `port = n/100 + 1`
  (1 = A). So `radioResetGpio=105` = **PB5**, not PD9 (a DSI lane, which is why
  it wasn't guessed at). `usb0PowerGpio=318` = PD18, `frontAuxSwitchGpio=319` =
  PD19. The reset getter is `0xe91ae27c` (config + `0xB9C`); all five tuner
  drivers pulse it low ~20 ticks then high, so it's **active-low**.
- **Released PB5 from FEL** (low pulse, then high): TWI1 still empty, with both
  bus lines idle high.
- **(Corrected below: this conclusion was wrong.)** **Why: the radio isn't an I2C tuner on this build.** Photos of the bench board
  show the 10-hole `ANT` tuner-module footprint **empty**, and the chip by the
  antenna can is a **Bluetrum ("AB") `CHXC14B5B`**, LQFP48, 26 MHz crystal
  (`YL260`). `Config.ini` has **`bArmRadio=1`** (the vendor calls the companion
  chip "ARM": `[ARM] armVolGain`, `armChannelA`), and `init.axf` contains
  `AB5301_`. So the radio most likely runs on the Bluetrum (Bluetrum audio parts
  commonly integrate FM), controlled over a UART, and the TWI1 tuner path and
  PB5 reset are only used on builds with a tuner module. The radio works on the
  owner's other, identical unit.
- **UARTs from `Config.ini` + `sys_config`:** `mcuSerialName=/dev/uart1` (PG12 TX /
  PG13 RX, func 7; `mcuChip=2`), `btSerialName=/dev/uart4` (PB02 TX / PB03 RX,
  func 7; AT commands like `AT#VN030606`). Which of these carries the radio
  commands isn't confirmed yet.
- **Listened on both from FEL** (`tools/fel/uart_sniff.py`, an edge-timestamping
  payload at 0.2 µs resolution): silent for 5 s each, and all four lines are held
  high externally (they stay high with the SoC's pull-down on). So the links are
  wired but command/response: the Bluetrum speaks only when spoken to. Next is
  reading the app's MCU protocol code and sending a harmless query.
- **Correction, from tracing the app:** `bArm*` flags mean the **F133** ("ARM")
  handles a feature instead of the external MCU. With `bArmRadio=1` the F133
  runs its own tuner drivers over I2C (`radioI2cName=/dev/twi1`); the MCU radio
  commands are the `bArmRadio=0` path. So the radio is *not* on the Bluetrum. The
  empty TWI1 in FEL most likely means the tuner is unpowered there. Also mapped:
  the MCU UART protocol (115200 baud, `02 80 CMD LEN DATA XOR`), its command
  set, and a separate MCU firmware-update mode. See
  [mcu-protocol.md](mcu-protocol.md).
- **FEL CPU clock ≈ 408 MHz.** One self-inflicted hang: `xfel read32` of the
  CLINT timer (`0x1400BFF8`) froze FEL; a power-cycle brought it back in FEL.
- **Next:** tuner reset pin, then panel init over MIPI-DSI,
  then a boot selector with watchdog fallback. Plan in
  [boot-and-recovery.md](boot-and-recovery.md#plan-clean-sheet-firmware-with-fallback).

---

## 2026-11-25 — hello.mod bricked the bench unit; recovered with a SPI clip

- **What happened:** the first `hostmod` test image (`hello.mod` in the
  `/mod/willow/readme.txt` slot, plus an `insmod` line in `/startup.sh`) flashed
  fine, then the unit hung at the boot splash on every power-up. Reflashing the
  stock image from a USB stick did nothing: the updater lives in the app, which
  never started. Cause still unknown (no serial log).
- **No SD slot.** The manual shows one, but this W022 has none fitted, so card
  recovery (PhoenixCard) was out. No labelled UART/FEL pads either.
- **Recovered** with a SOIC-8 clip on the XMC XM25QH128D flash and a Pico
  running `pico-serprog` with `flashrom` on the Mac. Two identical 16 MB reads,
  then the data partition was replaced with stock (only 3 × 4 KB blocks differed).
  A partition-only write verified and the unit booted normally.
  Full procedure: [boot-and-recovery.md](boot-and-recovery.md).
- **Debug UART located:** PB6/PB7 = F133 pins 80/79, the 17th/18th legs from
  the left on the top edge; the core-supply leg next to them (0.926 V) confirmed
  the orientation. A hand-soldering attempt bridged four legs (unit unpowered,
  to be cleaned up). Lesson: don't solder at 0.4 mm pitch without the right
  tools; probe with a needle, find a via, or use a repair shop.
- **Lessons:** back up the flash *before* running native code; never put
  untested code in the boot path without a skip switch; emulator passing ≠
  hardware passing.

---

## 2026-11-24 — First bench session: pipeline + two mod lanes validated on hardware

Unit: a second **W022** (badge **JOY-W022**), no speakers, driven entirely by
USB-stick firmware updates. Draws ~0.75 A @ 12.8 V idle.

### ✅ What works (validated on the live unit)

- **The whole USB-update pipeline.** build → MINFS repack → checksum fix →
  copy `Update/` to a FAT32 stick → unit auto-enters upgrade on insert → ~2 min →
  reboots itself. CarPlay/Android Auto stayed intact (phone paired, projection
  app worked) after flashing — confirming resource repacks don't disturb the
  licensed modules.
- **Custom boot splash (image lane).** Replaced the boot `logo1.jpg` with a
  generated "MODDED ✓" image; it showed on power-on. `logo1` is confirmed the
  boot-splash slot.
- **Menu relabels / translations (string lane).** Renamed the launcher "Logos"
  tile → "HELLO" (same length, in place) and "F-CAM" → "Backup Cam" (longer,
  forced a relocation). Both showed. So the repacker's **in-place *and*
  relocation** paths are both honored on-device.

### ⚠️ Lessons (the hard-won part)

- **The firmware code-draws its prominent, dynamic UI.** Editing `DATAV1` widget
  attributes (color/geometry) on dynamic widgets does **not** change the screen —
  the app (`init.axf`) repaints them at runtime. Confirmed by moving+recoloring
  the radio frequency (`Radio.data/ViewShowStrMainFreqNum`): the bytes changed,
  the screen didn't. The launcher is the same story — `MainApp.data` has **zero**
  editable widgets; the tiles' icons and labels are painted in code. **Re-skins
  therefore go through images, not widget edits.**
- **A label string lives in several files — edit the one the shown screen reads.**
  The launcher grid reads `Main.txt` / `SystemBar.txt`, **not** `Setup.txt`
  (editing Setup.txt's copy did nothing). Files are 34-col UTF-16LE TSV, BOM +
  CRLF, English = column index 2; a label often repeats across the language
  columns of its row (edit only col 2).
- **Labels clip to a fixed field width.** "Backup Cam" rendered as "Backup…".
  The clip width is a code constant (the tile text box is code-drawn), so
  longer translations must fit the space — widening the field would need an
  `init.axf` patch (code-tier, not a resource edit).
- **Each flash is a complete image, not a patch.** Every build starts from
  pristine `stock/` and applies only that build's edits; a prior relabel reverts
  unless re-included. Stack edits into one build to keep several at once.
- **The reset-hole step is unnecessary** on this unit — it auto-restarts after a
  flash. A 123 GB stick worked despite the vendor's "≤32 GB" guidance.

### Factory menu + resilience

- **Factory menu is installer-locked.** Settings → Factory Set → the stock
  default password **113266** is rejected ("invalid") — the installer changed it
  and stored it persistently (USB resource-flashes don't touch the config area).
- Of the five hardcoded 6-digit codes clustered in `init.axf`
  (`001106 / 112345 / 230762 / 123579 / 666666`), **`666666` opens a hidden
  "在线升级 / Online Upgrade" (OTA) screen.** With no network it blocks on a server
  call and freezes the UI (touch + buttons dead). **A power-cycle fully recovered
  it — no brick.** Worst case from a whole session of resource/menu experiments
  was a 5-second reboot: good evidence the flash-and-go path is low-risk.
- **Side-finding:** the firmware has a built-in **networked OTA** client. Relevant
  to the Bluetooth/WiFi network discussion and the common "I wish it had OTA"
  complaint — worth a future look (what server, is it configurable?).

### Takeaways for the project

- The two **flash-and-go** lanes that matter most — **custom images** and
  **menu relabels/translations** — are proven. They directly answer the loudest
  user complaints (ugly splash, confusing/poorly-translated menus).
- Teardown / NOR backup is **not** needed for any of this; it's a developer
  safety net for the *riskier* code-tier R&D (native modules, boot chain), so
  end users never open the case.
- The browser configurator (`web/`) can now ship these lanes with confidence —
  they're hardware-validated, not hypothetical.

---

## 2026-11-24 — Milestone 1 kickoff: `esMODS` trailer-table crack (bench session, no unit)

Offline RE against `stock/LTTF133.img`. Goal: map the module loader ABI
([lua-host.md](lua-host.md) milestone 1 — `esMODS_Install` contract, the
`auto.mod` descriptor/trailer format) well enough to emit our own loadable module.

### What was tried

- **The magic-split LZMA1 framing is confirmed structurally sound** (3-block `init.axf`,
  `auto.mod`), but **every** payload — including the working blocks — decodes with
  `needs_input` still true and a leftover tail. `auto.mod` block 0 (316,460 B stored)
  produces 521,207 B; the raw stream never reaches eof on its own.
- **The tails are not noise — they're the Melis symbol table.** `aenc.plg` ends in
  `r! nAbsType[%x] is not support!`, `d:\mod\cedar\aenc_pcm.drv`, `PDK.mod`,
  `eLIBs_fllseek` — the module export/reloc table, **uncompressed**, after the LZMA
  stream. `carplay.mod` block 2 has a high-entropy tail instead — so there are two tail
  styles, and the container is subtler than `[stream][table]`: no constant relates
  `orig = out + tail` (deltas ran −79…+317 across files).
- `charset.mod` is its own container variant: a 36-byte `26 00 40 e4`-prefixed header
  before the LZMA props; decodes to 2 bytes. Not cracked.
- Brute-force probing (per-block decodes, dict-size and props sweeps, tail-as-second-stream,
  FORMAT_ALONE, length-prefix theories) exhausted; all single-block-at-a-time hypotheses
  failed. The `orig`/`out`/`tail` relationship doesn't close, so this is now a
  **structural** problem: parse the ASCII tails as record tables (the `xx 05 f0 e4`-style
  u32 records around `PDK.mod`/`eLIBs_` strings) and match them against what
  `esMODS_Install` consumes — likely in a Ghidra session, not more Python probing.

### Findings worth keeping

- **The symbol table is in the trailer, uncompressed.** `aenc.plg`'s trailer (383 B) has
  `mpl_AencCom_newAdrvInfoChild`, `d:\mod\cedar\aenc_pcm.drv`, `PDK.mod`,
  `eLIBs_fllseek`, `%s:%04u` format strings, `40 e4`-flavored u32 records — first
  direct evidence of the module ABI's export/reloc layout.
- **Working symbol-table offsets in `init.axf`**: the loader's module-path pointer pool
  at `0x1583ec..0x158704` is where the `d:\mod\*.mod` names live (per
  [re-notes.md](re-notes.md)) — cross-referencing a trailer record against that pool
  is the next structural step.
- **Per-file trailer summary** (stream end / tail / ASCII tail start), all reproducible:
  `ldec_itx.plg` streams whole-file (no tail, out=21,312=orig exactly — the
  cleanest sample); `aenc.plg` stream ends at 2265, tail 383 (symbol table);
  `ldec_lrc.plg` 5222/466; `muxer.plg` 6704/712; `ardr_hw.plg` 1591/233.
  `auto.mod` blocks end 316,460/90532/10560 with out 521,207/329,875/69,117.
- Every `.plg`/`.drv` trailer observed ends in a **72-byte high-entropy record block**
  after the ASCII strings (`xx 05 f0 e4 00 00 00 00`-style u32 pairs) — that's the
  trailer's own structure, distinct from the strings.

### Status

`format-minfs.md` updated with these findings. Milestone 1 remains open at the
"crack the `.plg`/`charset.mod` containers" step; the Ghidra RE (loader ABI + trailer
tables) is the unblocked path.

---

## 2026-11-24 (later) — Milestone 1 cracked: the public D1s Melis SDK documents the whole module ABI

**Supersedes the "trailer-table" theory above.** Allwinner's Melis 4.0 source for the
D1s (F133 is the same die) is public — e.g. the `weidongshan/D1s-Melis` mirror on
Gitee. It contains `livedesk/beetles` (the exact framework path leaked from our
`init.axf`), the module loader (`ekernel/legacy/mod_install/`), the MINFS driver
(`ekernel/filesystem/fs/minfs/`), and a minimal sample module (`emodules/mod_test`).
Used here **as a reference only** — nothing from it is vendored into this repo
(Allwinner copyright, no clear licence; see [lua-host.md](lua-host.md) clean-room caveat).

### What it settled (all verified against `stock/LTTF133.img`)

- **MINFS stores modules as ELF *sections*, not one stream.** A dentry with
  `Attribute & 2` (MODULE) carries `ExtentLen` bytes of 32-byte section headers
  after its 4-aligned name: `Offset, RecSize, RecUnPackSize, Size, VAddr, Type, Flags,
  Attribute` (attr bit0 = magic section, bit1 = LZMA). Each section is
  **LZMA-compressed independently** (5-byte props + data, no end marker, unpacked
  size from the header — hence the old "`needs_input` never clears" symptom). The
  "tails" we chased were just the next section's bytes.
  → **All 170 sections across all 41 modules decode byte-exact**, including
  `carplay.mod`, `vdecoder.drv`, and every `cedar/*.plg` that used to be `complete=False`.
- **Modules are fixed-address, not PIC.** System modules load at their link
  address: `VA = 0xe0000000 + type × 1 MiB` (e.g. `carplay.mod` type `0x88` →
  `0xe8800000`, `auto.mod` `0x89`, `init.axf` `0x91`, `cedar.mod` `0x94`). The earlier
  "link base `0xe90e2e04`" was an artifact of flattening sections; `init.axf` `.text`
  is at **`0xe9100000`**.
- **The descriptor is the `ePDK.mod` magic section** (VA `0xffff0000`, 80 B):
  `magic[8], u32 version=0x01000000, u8 type, u32 heapaddr=0xF0000, u32 heapsize=0x400,
  mif{MInit, MExit, MOpen, MClose, MRead, MWrite, MIoctrl}` (64-bit pointers). Every
  stock module uses exactly the SDK's `mod_test/magic.c` template values.
  `esMODS_MInstall` maps PROGBITS/NOBITS(ALLOC) sections at their VAs, zeroes bss,
  then calls `MInit`. **There's no relocation table and no signature.**
- **Syscall ABI matches the SDK.** Kernel calls are `ecall` with
  `a7 = 0x10000000 | (group<<8) | slot` (the SDK's `CONFIG_KERNEL_USE_SBI` branch of
  `kapi.h`). Mapping every `ecall` in `init.axf`/`auto.mod`/`carplay.mod`/`cedar.mod`
  through the SDK's `SWIHandler_*_t` tables gives coherent names
  (`esFSYS_fopen/fread/fseek/mkdir/remove`, `esCFG_GetKeyValue`, `esKRNL_TCreate`,
  `esMODS_*`, `esMSTUB_*`), with only artifacts of my disassembly tracker left unmapped.
- Type IDs are a fixed table (`include/melis/emodules/mod_defs.h`); `0x75` =
  `EMOD_TYPE_DRV_SAMPLE` is an unused, collision-free slot for a test module.

### What this means for the Lua host

Milestone 1 is effectively **done on paper**. Building a module is now a plain recipe:
`riscv64-elf-gcc` (Homebrew), link at `0xe0000000 + type<<20` with the magic struct in
a `.magic` section at `0xffff0000`, write our own `ecall` stubs from the SDK's numbering,
then convert ELF → MINFS section format (our own Python; Allwinner's `tools/packtool/minfs`
is a Linux i386 binary we don't need).

### New gap found

The repacker can **replace** files but not **add** one. Loading at an absent slot
(`oak.mod` etc.) needs a new root-dir dentry *with a section extent*, which means
growing the directory. That's the next toolkit feature, along with teaching
`headunit decompress` the section-aware path (replacing the magic-split heuristic).

---

## 2026-11-24 (later still) — Toolkit catches up: section-aware decode, true MINFS root, `startup.sh`

### Shipped in the toolkit

- **`minfs.py` parses module section tables** (`Node.sections`, `Section`) and
  refuses to `repack` a module as a flat file.
- **`headunit decompress` rewritten around sections**: all **63 modules / 331
  sections** decode exactly; `--elf` emits an ELF with every section at its vaddr
  (Ghidra needs no base address). The magic-split heuristic is gone.
- **MINFS root now comes from the superblock** (root dir offset/size at +0x08). The
  old empirical scan started *inside* `/apps/` and ran on through sibling
  directories, merging them into a fake root. Effects of that bug: **28 files were
  invisible** (incl. 22 modules, `/apps/Config.ini`, `/startup.sh`, `mod/willow/`),
  and "aliases" like `/Setup.txt` = `/Language/Setup.txt` were really the same
  `Language/` entries read twice. True layout: `/apps/` (UI data, `Language/`,
  `Logo/`, `WallPaper/`, `init.axf`, `desktop.mod`, `Config.ini`), `/mod/` (modules,
  `cedar/`, `willow/`), `/etc/cedarx.conf`, `/res/`, `/startup.sh`, `/rootfs_ini.tmp`.
- **Legacy paths still work**: `find()` falls back to the unique node whose path
  ends with the given one (`/Setup.txt` → `/apps/Language/Setup.txt`,
  `/carplay.mod` → `/mod/carplay.mod`; ambiguous names like `readme.txt` raise).
  Every hardware-validated edit had hit the correct real file.
- **Regression:** `repack_selftest.py` passes; the web configurator's splash,
  wallpaper, logo-choice, typo-fix, and preview outputs are **byte-identical** to
  HEAD. Web `ASSET_V` bumped to 9.

### Findings

- **`/startup.sh` is a data-driven module load list**, run by the kernel shell at
  boot: `insmod d:\apps\desktop.mod` (+ commented `display.mod`/`orange.mod`).
  `insmod` = `esMODS_MInstall` + `MOpen`. **This is the preferred injection point**
  for the Lua host: one text-line edit, no slot interface to emulate. The SDK
  loader also accepts a plain (ELF32-layout) ELF from any path, so the host might
  load straight from SD/USB (bench: is removable media mounted that early?).
- **Absent `d:\mod\` slots are 5, not 10**: `oak`, `pace`, `miracast`, `carlife`,
  `eclink`. `update`, `wireless`, `sensor_play`, `vcoder`, `video_play` ship.
- **Old decoder offsets were shifted**: `init.axf` `.rodata` by +4 bytes, and its
  `.data` was garbled. `ViewShowStrRdsRt` is at vaddr `0xe9262348` (image offset
  1450824); docs now cite the vaddr. String sweeps that leaned on the old `.data`
  output may have missed a few hits there.
- `/apps/Config.ini` (366 lines, same sections as the device export) ships in the
  image, so it's likely the factory default and a useful reference for the Device
  settings editor.
- `/rootfs_ini.tmp` is the vendor packer's config: LZMA-compress `drv, mod, plg, axf`.

---

## 2026-11-24 (evening) — Milestone 2 built: `hostmod/hello.mod`, emulator-tested, ready for the bench

### Loading path (verified against the stock *kernel*, not just the SDK)

- Decompressed the kernel: `melis_pkg_nor.fex` is a `sunxi-package` whose
  `melis-lzma` item (at `0x400`) is a standard LZMA-alone stream → 2.24 MB image
  at `0x40000000` (OpenSBI then kernel).
- It contains the SDK's **plain-ELF fallback loader** (`invalid elf file to
  loader`, `module format cant recongnized`). Disassembly of `LDR_LoadELFFile`
  (`0x4010aef2`): `memset` 0x34 (ELF32 header), 0x28 (ELF32 section header), 0x80
  (magic peek), `fread(hdr, 0x34)`, `e_shentsize` from the file, `strncmp(name, 5)`
  for `MAGIC`, `strncmp(magic, 8)` for `ePDK.mod`/`ePDK.exf`.
- So a **plain MINFS file** (no module flag → ROMLDR ioctl returns `-EINVAL`)
  holding an ELF32-layout module loads via `insmod`. The stock image has two
  **empty placeholder files** (`/mod/cedar/readme.txt`, `/mod/willow/readme.txt`),
  so injection is *replace the placeholder + add one `/startup.sh` line*, both
  edits the repacker already does. No MINFS "add file" feature needed.
- Caught before hardware: `esMODS_MInstall` copies the **whole** MAGIC section
  into an 80-byte stack struct, so a descriptor padded to 128 B (to match the
  0x80 peek) would have smashed the kernel stack. Descriptor is fixed at 80 B,
  enforced by `_Static_assert` and by `pack-module`.

### Built

- `hostmod/`: clean-room `include/melis.h` (descriptor + `MELIS_MODULE()` macro +
  `ecall` wrappers whose numbers stock modules use), `module.ld`, Makefile
  (`riscv64-elf-gcc` 16.2, `rv64gc`, `medany`, `--no-relax`), `hello/hello.c`.
- `headunit pack-module` (ELF64 → Melis ELF32-layout, with descriptor/address
  checks) and `headunit install-module` (placeholder + `startup.sh` line,
  idempotent, CRLF-preserving).
- `scripts/emulate_module.py`: loads the packed file like the kernel, runs
  `MInit`/`MOpen`/the thread in Unicorn with a fake syscall layer. **PASS**: banner
  printed, handle returned, thread prio `0xd506` (= mid 213 << 8 | 6, the stock
  convention), `F:\HELLO.TXT` written (102 B); with no stick it polls F:–K: every 2 s.
- Test image: only `data_udisk.fex` + its checksum differ from stock.

### Next

Bench boot (procedure in [hostmod/README.md](../hostmod/README.md)). Success =
`HELLO.TXT` on the stick. Then: confirm the drive letter, try loading from the stick
directly (`insmod f:\x.mod`), and start on the Lua VM (milestone 3).

## 2026-11-26: first image on the LCD from our own code

Display stages 1–3 (`docs/display.md`) in one evening, ported from the
mainline Linux sun6i DSI / D-PHY (A100 variant) / sun4i TCON drivers into
DRAM programs run with `felrun.py`:

1. **DSI command path:** the JD9365 answers DCS reads with bus turnaround on
   the first try (power mode `0x08`, pixel format `0x70`). Its ID registers
   read zero.
2. **Panel init:** the 212-entry `[mipi_reg]` list from `sys_config` goes
   through as DCS short writes; the panel leaves sleep (`0x08` → `0x18`).
3. **TCON pattern over DSI video:** colour bars, stable. No display engine yet.

Next: stage 4, a DE2 mixer UI layer reading a framebuffer in DRAM.

Later the same evening: **stage 4, a framebuffer.** DE2 mixer 0 with one UI
layer scanning a 720×1280 buffer in DRAM, through TCON TOP into the TCON and
over DSI. Corner markers pinned down the orientation (buffer x runs up the
landscape screen, buffer y runs across). `tools/fel/fbshow.py` pushes any image
over FEL in ~8 s, and the screen shows it as it arrives. The display is now
ours: next is drawing on the device instead of from the host.

And then **drawing on the device**: `display.c` (pipeline bring-up, double
buffering) and `gfx.c` (landscape coordinates, rounded tiles, gradients,
Spleen bitmap fonts). A mock home screen draws in 44 ms on the F133, against
8 s to push one frame over FEL.

Then **touch**: `twi.c` + `gt911.c` in the DRAM kit. The GT911 answers after
its reset sequence and reports in landscape at 1024 × 600, so mapping to the
1280 × 720 screen is a plain scale. `touch.c` lights the tile under the finger
and leaves a dot trail: the dots land right under the finger. First
interactive screen from our own code.

**Vblank wait:** TCON0 `TRI_FINISH` gives the frame end in DSI mode, every
17,083 µs (58.54 Hz, exactly the panel timing). With `display_flip()` waiting
on it, double-buffered animation runs at 58.6 fps with no tearing; the same
bars drawn straight into the visible buffer show cuts.

**Event loop:** `uart.c` + `mcu.c` (listen-only AB5301 frame parser) +
`input.c` (touch and keys in one queue) + `app.c`. The knob moves a focus ring
and opens pages, taps open tiles and go back, the phone key shows a banner.
Everything works and feels instant. This is the skeleton of the firmware.

**Booting our firmware, step 1 (offline build):** a boot selector in the boot0
patch (`sel`, hooked at boot0's Melis load, reusing boot0's flash driver), an
image format at NOR `0x120000` (`mkfw.py`), and the firmware side (`fw.c`:
watchdog hand-off, "boot stock once"). The stock escape is holding the status
bar for 3 s, because the MCU doesn't report key holds (one frame per press).
Tested under FEL: the hold counts down, cancels on lift, and reboots into
stock. Also learned: calling boot0's flash driver from a FEL session hangs the
USB link, and RTC GP registers don't survive a power cycle. Nothing written to
the flash yet.

**It boots.** boot0 v2 written (`boot0-write.sh`, verified, the 16 KB after
boot0 untouched). Power on → BROM → boot0 → FEL window → selector → our image
at `0x120000` → our home screen with "NOR" in the status bar. No Mac, no FEL:
the unit runs our firmware from its own flash.

**Fallbacks verified:** a firmware image that hangs gets reset by the
selector's watchdog and the unit boots stock; an image with a broken checksum
is skipped (stock straight away); the status-bar hold boots stock once. The
bench unit now boots our firmware by default, with stock always one gesture
away and the FEL window still first on every boot.

**Watchdog petting:** the firmware now restarts the selector's 8 s watchdog
from its main loop instead of disarming it. No spurious resets in normal use;
a deliberate freeze (Settings page, phone key) restarts the unit back into our
firmware. Hangs at startup still fall back to stock.

**Amp standby pin: not an F133 GPIO, as far as the firmware shows.**
`sys_config`'s only amp pin is the generic template's `gpio-spk = PH9` under
`[codec]` with `codec_used = 0` (the F133 has no port H; the internal codec is
unused). The stock app's configurable GPIO keys (all listed in `init.axf`:
`radioPowerGpio`, `antPowerGpio`, `subwoofGpio1/2`, `frontPowerGpio`, …) have no
amp or mute pin, and the app mutes through `CSystemSetup_MuteOn`. The unit's `Config.ini` pins (app numbering port×100 + pin: 318 = PD18 `usb0PowerGpio`,
319 = PD19 `frontAuxSwitchGpio`) aren't amp pins either. Likely conclusion: the
amp's standby/mute is driven by the MCU or by the sound processor's output stage,
not by a pin the app names. Next evidence: the amp
chip's marking, and the mute frame stock sends the MCU (from `init.axf`
  around `CSystemSetup_MuteOn`; we can't watch stock's UART TX live).

**Radio audio, first attempt (2026-11-26/27, `tools/fel/dram/radio.c`).** Stock
plays 101.1 MHz from the rear RCA (checked through a USB line-in). From FEL: `A7
[04 00]` (source = Radio) alone gets no reply. After `A0` the MCU answers with
its version (`AB5301_20260106_2125W`), BT status text (`81 D4`), `A6`/`B9`/`BF`
frames and the heartbeat, and acks `A7` (`02 80 A7 01 00 26`). TWI1 stays empty
at every address even then, with PB5 pulsed. The app's `radioModule=0` driver is
an Si4730 at `0x11`, but the board's tuner-module footprint is empty, so the
radio on this build probably isn't that I2C tuner. As before, `A0` led to a reset
a couple of minutes later (heartbeat unanswered); the unit came back up in ours.
`twi.c` now sets up the TWI1 and TWI2 pins too.

**Radio audio, rounds 2–4.**
- **TWI1 is PB4 (SCK) + PB5 (SDA), function 4** (Linux `pinctrl-sun20i-d1.c`);
  `sys_config`'s `PG14` is EMAC in that slot, and the app's "radio reset" PB5 is
  the bus's SDA. Empty on the right pins too, with the MCU in radio mode, so this
  board has no I2C tuner: the app drives an absent Si4730.
- **MCU start-up list** (from `init.axf` `0xe92742c8`): `A4`, `A0`, `B7 [02]`,
  `C3`, `BA`, `A7 [0F 00]` (`B3` skipped when `bArmRadio=1`), all acked; `A7
  [04 00]` sets `A6` data[1] bit 0x40.
- **Keep-alive:** the MCU sends `81 B2 [00 CE 00 00 00 00]` every 2–3 s and resets
  the F133 after ~2.5 min if unanswered. The app echoes it as **`B0 [CE 00 00 00
  00]`** (`02 80 B0 05 CE 00 00 00 00 FB`); answering once stopped the pings.
  `B0 [CE 01 …]` is a separate "host up" announce.
- **Still no sound:** BD3702 init + every input 0–15 at −10 dB leaves the rear
  RCA at the noise floor, not even switching clicks. Stock mutes only through
  BD3702 volume (reg `0x20` = `0xFF`), so the dead output is past the BD3702 or
  the radio audio doesn't come in the way we think.
- **Warm hand-off attempt:** importing Config.ini in stock reboots the unit, but
  the app mutes at the "success" toast first (recording: strong signal, then
  digital zero), so it can't show whether the path survives an F133 reset. Our
  FEL runs sit at the iMic's analog noise floor instead, so the RCA stage may be
  live with nothing feeding it.
- **MCU-radio frames:** `B3 [01]`, `B3 [00]` (the app's MCU-radio init) and
  `B0 [60 00 00 hi lo]` (set frequency, tried in 10 kHz and 100 kHz units) get no
  reply and no sound. The MCU acks `A0`, `A4`, `A7`, `B7`, `BA`, `C3`; it
  doesn't ack `B0` or `B3`. RCA still at the iMic's floor for 100 s.
- **Open for next time:** where stock's FM actually comes from. Leads: (1) board
  photos around the antenna input/shield can for a tuner IC; (2) sniff stock with
  the Pico: TWI1 (does the Si4730 traffic get ACKs?), TWI2 (what stock writes to
  the BD3702), UART1 TX (every frame stock sends the MCU); (3) the debug UART log
  (`bPrintLog=1`, PB6 at 576000) would answer it directly, but needs the case
  open and a safer connection than hand-soldering.

**A tuner does answer in stock (2026-11-27).** On the bench unit, stock radio
scan fills empty presets, and seek and step tuning work. Those need tuner
readback (station valid, RSSI), and the app's only radio path is I2C to an
Si473x at `0x11` on `/dev/twi1`. So the tuner exists and answers in stock; FEL
hasn't reached it yet. The F133 datasheet lists three TWI1 pin options:
- PB4/PB5, function 4: scanned, empty;
- PE0/PE1, function 4: not scanned yet;
- PG8/PG9, function 3: not scanned yet. PG8 is also the GT911 reset line.

`sys_config`'s PG14 can't be TWI1 at all. Next FEL test: full MCU start-up plus
radio mode, then scan TWI1 on all three pin pairs.

**🎉 Radio from our own code (2026-11-27).** The tuner bus is **bit-banged**: the
stock Melis kernel has a software I2C driver (`hal_twi_sim_*`) and runs
`/dev/twi1` on plain GPIOs, **SCL = PG14, SDA = PB4**, exactly as the board config
says. (The config isn't wrong; PG14 just can't be the *hardware* TWI1.) PB5 is
the tuner's reset (active-low), as `radioResetGpio=105` says.
- **Found by** `tools/fel/dram/bbscan.c`, a software I2C scan after the MCU
  start-up plus radio mode: `0x11` answers on PG14/PB4 and nothing on the other
  combinations.
- **`radio.c` over `bbi2c.c` (software I2C, ~50 kHz):**
  - POWER_UP FM `01 D0 05`;
  - GET_REV: **Si4730, firmware 6.0, revision D**;
  - the app's 33 properties;
  - tune 101.1 MHz in 43 ms: valid, RSSI 72 dBµV, SNR 26 dB;
  - BD3702 init, input `0x0B`, volume `0x8A`.
- **Rear RCA level 0.010 RMS, the same as stock (0.009).** Signal over 30 s:
  RSSI 48–52 dBµV, SNR 25–29 dB, 100 % stereo (coat-hanger antenna).
- **Input sweep:** the radio is heard on several BD3702 input codes besides
  `0x0B` (silent on others). The exact input-selector mapping is still to work out.
- **Not yet checked:** whether the MCU start-up is needed at all (it may only
  matter for the MCU's own reasons), and whether RDS works. The Si4730 has no
  RDS; its sibling the Si4731 does.
- **Kernel analysis confirms it** (static, `melis_pkg` kernel at 0x40000000):
  - **Every `/dev/twiN` uses the software driver** (`init_twi_device` registers
    twi0–4 with the sim ops). That includes `/dev/twi2` for the BD3702 and the
    MFi chip.
  - Only the touch driver uses the hardware TWI controller.
  - **Pins come from `[twiN]` with the function forced to 0 (GPIO)** and pull-ups
    on. The first entry is SCL, the second SDA.
  - **SCL is push-pull with no clock stretching.** SDA is released only for ACK
    and read phases.
  - Default 100 kHz means a ~6 µs half-period, about 80 kHz in practice.
  - **The kernel does nothing to power the tuner,** and the config has no
    tuner pin besides the reset. So the tuner is likely always powered, and the
    MCU start-up may not be needed for the radio (untested).
  - `[twi_para]` is a bootloader setting the kernel never reads.

**Radio page in our firmware (2026-11-27).** The FM radio moved from a test
program into the boot firmware (`tools/fel/dram/tuner.c`, `radio_ui.c`):
- **Tuner and sound:** `tuner.c` drives the Si4730 without blocking (tune and
  seek run while the UI keeps drawing and the watchdog is petted) and the
  BD3702 (input, volume, mute).
  - US de-emphasis (75 µs), 200 kHz steps.
  - Seek stops at RSSI ≥ 20 dBµV and SNR ≥ 6 dB.
  - **No MCU traffic is needed for the radio.**
- **Page:**
  - large frequency, signal meter, RSSI/SNR, stereo indicator;
  - seek, ±0.2 MHz, Scan → a Stations list (20 per page);
  - tap to listen, hold to add or remove a favorite;
  - 6 favorites in the bottom row; volume and mute.
- **Knob:** volume by default; push for FAVORITES, push again for TUNE. A ring
  shows what the knob controls while it's in use. 5 s idle → back to volume.
- **Scan on the bench** (coat-hanger antenna): 31–33 stations, 88.1–107.5 MHz,
  in about 15 s.
- **Fixed on the way:** `ticks()` is a 32-bit 24 MHz counter that wraps every
  179 s. Test timeouts over that overflowed (a "10-minute" run quit after about
  65 s, which looked like a scan hang), and banners and press timing in the boot
  build would have glitched. Added `millis()`, a wrap-free millisecond clock.
- **Still RAM-only:** favorites and volume reset on power-up. Next: a settings
  sector (the last 4 KB of our slot), then names via an on-screen keyboard.
- **Size:** 39 KB of the 64 KB slot.

**Bluetooth audio and key LEDs (2026-11-27).** `tools/fel/dram/bttest.c`:
- **Audio:** BD3702 input `0x0A` plays the phone's Bluetooth audio from the
  rear RCA.
- **Controls:** play, pause and next work as raw `AT#` commands on UART4.
- **Track info:** the module reports it (`MI` title/artist/album/length, `MP`
  position every second).
- **The module is a LITIANTAI WB020,** not the AB5301 as first guessed. Details
  in [mcu-protocol.md](mcu-protocol.md).
- **Key LEDs:** set to a fixed colour with `B0 [FE 00 00 05 m]`, which ends the
  colour cycling.
- **Now Playing page** (`bt.c`, `bt_ui.c`), tile 2:
  - title, artist and album;
  - a progress bar with times;
  - prev, play/pause and next;
  - the knob does volume and its push does play/pause.
  - Opening the Radio or Bluetooth page switches the BD3702 input, and the
    volume is shared (`sound_*` in `tuner.c`).
  - At boot the firmware sets the key LEDs to white.
  - Titles are folded to ASCII for our fonts (é → e, other characters → `?`).

**Bluetooth phone calls (2026-11-27).** `call_ui.c`:
- **What happens:** an incoming call pops up over any page with the caller's
  number and Answer / Decline. In a call it shows a timer and Hang up; the knob
  push answers or hangs up and the knob turn sets volume.
- **Tested with a real call:** ring, answer on the unit, two-way audio, hang up
  from the unit.
- **Audio:** call audio uses the same BD3702 input as music (`0x0A`), with no
  MCU source command. The ringtone comes through too (in-band).
- **Mic:** the wired mic feeds the WB020 directly, so our code does nothing for
  it. The caller reported it sounded a bit muffled: narrowband HFP audio plus a
  cheap mic. Echo cancel and mic gain are for later.
- **If the call is answered on the phone,** an iPhone keeps the audio on its
  earpiece until "CAR BT" is chosen as the output.
- **Module lines:** `ID<num>` ringing, `IC<num>` dialling, `IG` active, `IF`
  ended; `CE` answer, `CF` reject, `CG` hang up.
- `calltest.c` (auto-answer, source command, input sweep) is kept for future
  call debugging.

**Saved settings (2026-11-27).**
- **What's saved:** volume, mute, last source, last station, the 6 favorites
  (with room for names) and the key LED colour. They live in **the last 4 KB of
  our slot (`0x12F000`)** and survive a power cycle.
- **Booting:** the unit boots into the last source's page (Radio or Bluetooth).
- **`spinor.c`:** our own SPI0 flash driver, at 4 MHz.
  - Reads may go anywhere.
  - **Erase and program refuse any address outside the settings sector.**
  - It sets the controller up per operation and restores it after, because
    leaving it changed wedged xfel's flash helper under FEL.
  - Checked against xfel: the same 4 KB gives the same hash.
- **`settings.c`:** a `HSET` header with a CRC32. A bad or blank sector means
  defaults. Modules just change `cfg`, and it's written 3 s after the last
  change, so a knob spin is one write.
- **Firmware limit:** now 60 KB (`FW_APP_MAX`; `mkfw.py` enforces it; boot0's
  own limit is unchanged).
- **`fw-write.sh`:** erases only `0x120000`–`0x12F000` and fails the verify if
  the settings sector changed.
- **Tested:** settings saved under FEL; the sector decoded (CRC good); after
  power cycles the unit came back with volume, station and favorites, and on
  the right page both ways.
- **Also:** a volume number above the bar.

**Settings page (2026-11-27).** Tile 4 (`settings_ui.c`):
- **Button colour:** 7 solid colours, applied at once and saved. "Cycle" and
  "off" were dropped: the MCU accepts and echoes them (`ledtest.c`), but on the
  bench the buttons didn't follow reliably.
- **Screen brightness:** 10 steps with `−`/`+` or the knob, saved. It's hardware
  PWM7 on PD22 (24 MHz / 1200 = 20 kHz). The first try left the screen dark
  because the PWM bus gate was at the wrong address; it's `0x020017AC`, as the
  earlier PWM test had already found (`bltest.c` confirmed the registers).
- **System:** reboot to stock (tap twice), the watchdog freeze test (moved here
  from the phone key), and a version line (tuner, Bluetooth module, build date).
- **The MCU start-up list is now sent at boot** (`mcu_start`: `A4 A0 B7 C3 BA A7`
  and "host up" `B0 CE 01`). Without it the key-LED command was ignored and the
  buttons stayed dark. After `A0` the MCU pings every 3 s (`81 B2 [00 CE]`);
  `mcu_service` answers `B0 [CE 00 00 00 00]`, and pings and LED echoes are kept
  out of key handling.
- **Tested:** colour and brightness came back after power cycles. 51 KB of 60.
- **Next:** auto brightness from the illumination (headlight) wire, once its MCU
  frame is found; the stock config has day/night levels (90/40).

**F133 audio out, with DMA (2026-11-27).**
- **Routing:** the F133's only analog output is its headphone driver (HPOUTL/R),
  which feeds **BD3702 input 0**. Stock uses `armChannelA=0` and
  `mediaChannelA=0`, even though `sys_config` says `codec_used=0`.
- **Clock:** PLL_AUDIO1 3072 MHz → /5 → /25 = 24.576 MHz DAC clock, FS /512 =
  48 kHz.
- **Registers:** from the Linux D1 codec driver (`sun20i-codec.c`,
  smaeul/linux), `sun6i-dma.c` and `ccu-sun20i-d1.c`.
- **`audtest.c`:** the first tones, fed to the FIFO by hand. Recorded from the
  iMic: 440.0 / 1000.0 Hz exact, both channels, 600,000 frames in 12.5 s.
- **`audio.c`:**
  - DMA channel 0 loops forever over two descriptors, one per half of an
    8192-frame ring, to the codec FIFO (DRQ 7). It uses no interrupts.
  - `audio_service()` reads the channel's current source address and refills
    about 100 ms ahead, then cleans the D-cache (it's write-back).
  - A 4-voice mixer for beeps and clicks, with 3 ms soft edges.
- **`dmatest.c`:** with the loop stalling a random 0–80 ms between services,
  there were 0 underruns. The 1 kHz tone held steady to within 2 % with no
  dropouts, and the notes and clicks had the right lengths.
- **Quirk:** about 1.2 s of silence after power-up. It's the headphone driver's
  anti-pop ramp.
- **Gotcha:** sox on the iMic writes 32-bit samples under a 16-bit WAV header,
  so read recordings as int32 stereo.
- **Next:** the BD3702 *switches* inputs and doesn't mix them, so a UI click
  over the radio or Bluetooth needs a mixing input, if the chip has one, or a
  brief switch. Clicks are easy where the F133 is the source (home screen,
  games).
- **Mixing input checked (`mixtest.c`):** the BD3702 matches the BD37534
  datasheet. Mixing is register `0x30` only (`0xFF` off, `0x80` 0 dB); `0x03` is
  loudness setup, not mixing. The mix input is a separate mono pin (`MIN`) that
  is added at the *front* faders. With the radio on and mixing at 0 dB, no F133
  tone reached the rear RCA. Stock never enables mixing, so `MIN` is probably
  unconnected; the front outputs can be checked once a speaker is on the bench.
- **DMA position fix:** reading the current source address right at a
  descriptor switch can give a stray value, which caused 45 false underruns in a
  tight loop. It now takes the value only when two reads agree, and ignores small
  backward steps: 0 underruns since.
- **Touch sounds in the app:** `audio_init` at boot, `audio_service` every loop
  pass, and a click on touch-down. `sound_idle_f133()` (tuner.c) switches the
  BD3702 to the F133 only while the source is Bluetooth with nothing playing and
  no call; the app's logical source routing is unchanged. On the radio, taps are
  silent and the radio keeps playing. Settings has a "Touch sounds" toggle
  (saved). 53.8 KB of 60.

**Doom runs on the head unit (2026-11-27).** `tools/fel/doom/`:
- **Source:** doomgeneric (GPLv2) at a pinned commit, plus the shareware
  `DOOM1.WAD` (v1.9, SHA-1 checked). Both are fetched by `fetch.sh` and not
  committed.
- **Our pieces:**
  - **`libc.c`:** a bump allocator (32 MB above the framebuffers), strings,
    `printf` to our log, memory-backed files (`doom1.wad` from
    `felrun --load`, writes go to a sink), and `exit()` back to FEL via setjmp.
  - **`dg_f133.c`:** a 320×200 → 960×600 blit into the rotated buffer.
    Controls: touch joystick, Use/Fire margins, knob turn/fire, yes/no prompts.
  - **`snd_f133.c`:** DMX sound lumps through `audio.c`'s new PCM voices: 8
    voices, 8-bit, resampled to 48 kHz, stereo-panned. Music is a silent stub
    for now.
- **Speed:** 2–3 fps at first, because **the D-cache is off under FEL**
  (`mhcr 0x109`). Doom sets `mhcr = 0x11ff` (D-cache, write-allocate, branch
  prediction); our code already flushes before the display or DMA reads. That
  gave 19.5 fps. Then 8-byte `memcpy`/`memset` in `lib.c` and a direct
  3-column blit gave **29.2 fps**: two panel refreshes per frame, near Doom's
  35-tic ceiling.
- **Also:** `start.S` turns the FPU on, and `felrun.py --load ADDR:FILE`.
- **Run:**
  `tools/fel/felrun.py doom/doom.bin --load 0x43800000:doom/doom1.wad --timeout 3600`
- **To consider:** turning the D-cache on in the head-unit app too. The UI
  draws with the cache off today (a full home screen took 44 ms).

**USB device mode from our own code (2026-11-27).** `tools/fel/dram/musb.c`
is a polled driver for USB0's MUSB controller in device mode. It handles
endpoint 0 (standard requests, plus a class hook) and bulk/interrupt
endpoints. Register offsets follow Allwinner's remapping (Linux
`drivers/usb/musb/sunxi.c`, used as a reference).

`usbtest.c` takes over the port from the boot ROM's FEL device and comes back
as a **CDC-ACM serial port**. On the Mac it shows up as
`/dev/cu.usbmodemF133_00011` ("Head Unit serial (USB test)", `1209:0001`, the
pid.codes test ID) **at high speed**, 1.2 s after the takeover. It sends a line
every second and echoes what the Mac sends. Run it with
`felrun.py dram/usbtest.bin --usb-serial 30`.

- **The trap: the boot ROM drives FEL's USB with interrupts and leaves them
  on.** At first its own handler answered the host. The Mac saw a nameless
  device (the boot ROM re-enumerating as FEL), our counters stayed at
  0 resets / 0 setups, and the screen went white. With our own `mtvec`, the
  first USB interrupt landed in our crash screen as mcause `0x8000…000B`
  (machine external interrupt).
  Fix: `csrci mstatus, MIE` and `mie = 0` before taking over. Anything that
  takes over a boot-ROM peripheral under FEL needs this.
- **No clock or PHY set-up was needed under FEL:** the boot ROM leaves USB0
  powered, clocked and routed to the MUSB. For NOR boot, the PHY and clocks
  will need setting up ourselves.
- **Debugging aids kept in `usbtest.c`:** live enumeration stats on screen,
  the last 6 SETUP packets in hex, and a red crash screen showing mcause, mepc
  and mtval.
- **Next:** CDC-NCM, so the Mac gets a network interface to the unit. That's
  the transport CarPlay runs over, testable without an iPhone.

**USB networking (CDC-NCM) to the Mac (2026-11-27).** `ncmtest.c` turns the
unit into a USB network adapter. It reuses `musb.c`, which now tracks
`SET_INTERFACE` and sends whole multi-packet transfers. NCM is the transport
wired CarPlay runs over, so the Mac stands in for the iPhone here. macOS
needs no driver: a new interface (`en14`) appears 1.6 s after the takeover.
A tiny responder on the unit (no IP stack yet) handles:
- **DHCP:** gives the Mac `192.168.133.2`, with no router or DNS, so the Mac's
  own routes are untouched;
- **ARP and ping** for `192.168.133.1`.

Results: the Mac had its address 4.7 s after the takeover; **10/10 pings at
~0.9 ms**; 1,000-, 1,400- and **1,472-byte** pings (full 1,500-byte packets,
three USB packets each way) all answered. The unit's counters: 1 bus reset,
16 setups, high speed, 77 frames in (IPv4 and IPv6), 14 out, **0 bad NTBs**.

- **Notes:**
  - NTB-16 only; one datagram per IN NTB; OUT NTBs are capped at 2 KB.
  - The interface comes up after `SET_INTERFACE` alt 1 plus a
    `CONNECTION_SPEED_CHANGE` and `NETWORK_CONNECTION` notification on EP1.
  - macOS ignores the iMACAddress string (`ether 02:00:00:00:00:00`).
- **Run:** `felrun.py dram/ncmtest.bin --usb-net 60` finds the interface,
  waits for DHCP and pings.
- **Toward CarPlay:**
  - CarPlay additionally needs iAP2 on a second interface and the USB role
    switch.
  - `carplay.mod` brings its own lwIP, so the host only passes NCM frames
    through `ncm_send_cb` (see `docs/carplay-host.md`).

**USB host mode: our code reads an iPhone (2026-11-27).** `iphonetest.c`
(read-only) switches USB0 to host and reads the device, configuration and
string descriptors of whatever plugs in. It sends nothing else: no
`SET_CONFIGURATION`, no vendor requests, and the serial-number string is not
read. Run it with `felrun.py dram/iphonetest.bin --detach`, then swap the Mac's
cable for the device.

- **The ports:**
  - **USB-A is USB0** (the FEL port, dual-role MUSB) and the **wired CarPlay
    port**: stock starts wired CarPlay there.
  - **USB-C is the other controller** (USB1, host-only): it charges, but stock
    won't start CarPlay there, and our USB0 code doesn't see devices on it.
- **USB-A's 5 V is a GPIO: PD18** (`usb0PowerGpio=318` in the unit's
  `Config.ini`, decoded earlier in this log). Without it, nothing connects.
- **The role switch:** the MUSB picks host or device when a session starts.
  End the FEL session (`DEVCTL = 0`), force the PHY's ID low and VBUS valid
  (ISCR at `USB0 + 0x400`), turn on PD18, then start a session
  (`DEVCTL = 1`). `DEVCTL` then reads `0x5D` (host) once a device is attached.
- **Result:** the iPhone reads as `05AC:12A8` "Apple Inc." / "iPhone" at high
  speed, with 0 errors. It has 4 configurations:
  1. PTP;
  2. USB audio + HID;
  3. PTP + usbmux (`FF/FE/02`);
  4. PTP + usbmux + tethering (`FF/FD/01`, 3 alts).

  There are no CarPlay interfaces, as expected: after the role switch the
  iPhone is the host and the head unit presents iAP2 + NCM.
- **Not charging** during the test: we never configure the phone, and Apple
  phones also look for charger signalling.
- **Next:** the role-switch request and the device-side interfaces stock
  presents afterwards.

**The wired-CarPlay role switch works, and the iPhone answers iAP2
(2026-11-27).** `carplaytest.c` does what stock does (`docs/carplay-usb.md`):
1. USB0 is host, with PD18 on for USB-A's 5 V. It reads the iPhone's device
   descriptor and sends `SET_CONFIGURATION 1`.
2. It sends `C0 53` (the phone answers `01 00 00 00`), then `40 51` (wValue 0).
3. The phone drops off the bus about 66 ms later and comes back as the **host**.
4. USB0 then presents stock's gadget: `0525:A4A1`, iAP `FF/F0/00` "iAP
   Interface", and CDC-NCM.

On the bench (iPhone, iOS current as of today):
- 1 bus reset and 17 SETUPs;
- **configured at high speed**;
- the phone reads strings 4–6;
- it answers our iAP2 detect packet (`FF 55 02 00 EE 10`) with the same 6 bytes.

There was no pop-up, and the phone charges throughout. NCM stays down (the
phone never selects alt 1 on interface 2): iOS only brings it up inside a
CarPlay session, which needs iAP2 link set-up and MFi authentication.

**The host-to-device switch needs a full controller reset.** Clearing
`DEVCTL`, forcing ID high and reconnecting leaves the MUSB in a state where no
host sees it, even after 8 reconnects with gaps of up to 2 s. Adding stock's
PHY steps (`0x410` VBUSVLDEXT/SIDDQ, `0x420` OTG select) doesn't help. What
works: pulse the USBOTG0 reset in the CCU (`USB_BGR` `0x02001A8C` bit 24),
then set ISCR, the PHY and the device registers from scratch.

Found with `carplaymac.bin` (`-DMACTEST`), a self-test against the Mac that
needs no iPhone:
1. 3 s in host mode;
2. each variant for 8 s;
3. only variant 2 enumerates on the Mac (as "NCM Gadget", high speed).

Stock gets the same effect by unloading its EHCI host driver and initialising
the UDC.

**Next:** the iAP2 link layer (SYN/ACK packets on the iAP endpoints), then
identification. Authentication needs the MFi chip on `/dev/twi2` (0x10),
which is the point where `carplay.mod` (or our own iAP2 code) has to take
over.

**iAP2 link up: the iPhone asks for our certificate (2026-11-27).**
`carplaytest.c` now runs a minimal iAP2 link layer on the iAP endpoints:
1. it sends the detect packet;
2. it sends a SYN with version 1, 4 outstanding packets, max packet 4096,
   retransmit 1500 ms, cumulative ACK 73 ms, 30 retries, 3 cumulative ACKs,
   and one session (id 10, control, version 1);
3. it ACKs the phone's SYN+ACK and every data packet.

The phone answers with SYN+ACK (`C0`) carrying `01 7F FFFF 05DC 0049 1E 03
0A 00 01`: our timers and session accepted, its own window 127 and max
packet 65535. One SYN was enough, with no RSTs and no checksum errors.

Its first control message is **`AA00` RequestAuthenticationCertificate**
(6 bytes, no parameters). Answering it needs the MFi coprocessor's
certificate (the chip on `twi2`, address 0x10).

**iAP2 authentication succeeds with the unit's own MFi chip (2026-11-27).**
The coprocessor on TWI2 (`0x10`) is an MFi 3.0 part: device version `0x07`,
protocol 3.0, and a 607-byte certificate.

The chip needs this access pattern:
1. Write the register address, then STOP.
2. Keep retrying **only the read** until the chip ACKs. It NACKs while busy;
   the certificate-length read takes a few ms.
3. Don't re-send the pointer on each retry. That restarts the chip's work, so
   the earlier code never got past register `0x30`.

Signing uses the challenge at `0x21` and start bit `0x10` = 1. It then polls
`0x10` until status (bits 4–6) = 1, and reads the length at `0x11` and the
signature at `0x12`. It takes about 390 ms. `twi.c` gained `twi_timeout_us`
for long clock-stretches.

On the bench, `carplaytest.c` answers each iPhone message as follows:

| Phone sends | We reply |
|---|---|
| `AA00` | `AA01` with the certificate (param 0) |
| `AA02` (32-byte challenge) | `AA03` with the 64-byte signature (param 0) |

The phone then sends **`AA05` AuthenticationSucceeded**, followed by **`1D00`
StartIdentification**.

The certificate is sent only to the phone and is never logged.

**Next:** IdentificationInformation (`1D01`), which declares what the accessory
supports. CarPlay over USB needs its own component.

**Identification accepted, and the iPhone brings up the CarPlay network link
(2026-11-27).** With stock's IdentificationInformation (our own name), the
phone answers `1D02` IdentificationAccepted, then sends `4E0B`
DeviceTimeUpdate and `AE01` PowerUpdate (after our `AE00`/`AE03`).

It then starts on NCM with **`SET_CRC_MODE`** (`21 8A`, wValue 0). We advertise
CRC support (bmNetworkCapabilities `0x11`, as stock does), so this request
must be accepted: stalling it leaves the link down. With that fixed, the
phone:
- sets the packet filter (`21 43`);
- selects alt 1 on interface 2 (**NCM up**);
- sends IPv4 and IPv6 frames: 94 in the first ~20 s with 0 bad NTBs,
  including DHCP requests (UDP 67) and mDNS (UDP 5353).

**Next:** answer on that link. Stock uses a static 192.168.31.160 plus IPv6
link-local, advertises `_airplay._tcp` and connects to the phone's
`_carplay-ctrl._tcp` (`docs/carplay-iap2.md` section 4). That's the start of
the CarPlay session proper.

**Where wired CarPlay stands (2026-11-27).** Every step below runs in our
firmware (`tools/fel/dram/carplaytest.c`), on the bench unit, with a current
iPhone:

| Step | Status | Notes |
|---|---|---|
| USB-A host mode + 5 V | done | USB0, PD18 |
| Role switch (`C0 53`, `40 51`) | done | phone drops off after ~70 ms |
| Back as a device | done | needs a USBOTG0 CCU reset |
| Stock's iAP + NCM gadget | done | configured at high speed |
| iAP2 link (detect, SYN, ACK) | done | |
| Authentication | done | MFi 3.0 chip on TWI2, `AA05` |
| Identification | done | stock's layout, `1D02` accepted |
| Power and time messages | done | `AE00`/`AE03` out, `4E0B` and `AE01` in |
| NCM link | done | phone selects alt 1; DHCP and mDNS traffic |
| Our side of the link | done | IPv6 link-local, ND, mDNS `_airplay._tcp` (see below) |
| CarPlay start (`0x4300`/`0x4301`) | done | phone connects to our port 7000 |
| Pairing (pair-setup, pair-verify) | done | SRP-6a 3072, Ed25519, X25519; our own code + Monocypher |
| Encrypted control channel, MFi-SAP | done | phone accepts the chip's signature |
| CarPlay session (SETUP, /info, RECORD, screen stream) | done | H.264 High L3.1 1280×720 arrives and decrypts |
| H.264 decode on the VE, touch, audio | next | `docs/video-decode.md` |

The last two rows are where hosting stock's `carplay.mod` (the chosen
direction, `docs/carplay-host.md`) or a large amount of our own code comes
in. Everything above them is now ours and understood. It is also the part
the module expects its host to provide: the USB gadget, the role switch, and
the iAP2 and NCM transport (`MIoctrl` 13).

**What the iPhone does on the CarPlay link (2026-11-27).** `carplaytest.c`
now decodes mDNS on the NCM link, read-only. It keeps only service-type
names: instance names can contain the phone's name and are never stored or
shown.

About 30 s after NCM comes up, the phone:
- **queries (looks for):** `_airplay._tcp`, `_raop._tcp`, `_airplay-bds._tcp`,
  `_companion-link._tcp`, `_rdlink._tcp`, `_hap._tcp`, `_hap._udp`, and `ANY`
  for `_remotepairing._tcp` and `_apple-mobdev2._tcp`;
- **announces:** `_remotepairing._tcp` and `_apple-mobdev2._tcp` (SRV records
  with high ephemeral ports). It doesn't announce `_carplay-ctrl._tcp` yet,
  presumably until it finds an AirPlay receiver;
- **IPv4:** sends DHCP DISCOVERs from `0.0.0.0` (5 in 30 s; nobody answers)
  and ARP. It also uses IPv6.

**Next:** answer as stock does. That means an IPv6 link-local address with
neighbour advertisements, and an mDNS response for `_airplay._tcp` with
stock's TXT record. Then watch for the phone's TCP connection.

## 2026-11-27 (night): the iPhone connects to us and asks to pair

**Our side of the network.** `carplaytest.c` now has an IPv6 link-local
address (`fe80::f1:33ff:fe00:2`), answers neighbour solicitations and pings,
and answers `_airplay._tcp` with stock's exact records (instance `CarPlay`,
`Computer.local:7000`, stock's TXT; `docs/carplay-iap2.md` §5). A Mac on the
same gadget resolves all of it with `dns-sd`.

**That wasn't enough: the phone kept asking and never connected.** The missing
step is an iAP2 exchange that stock's identification never declares (found
by reading the public receivers xcertplay and LIVI; nothing copied;
`docs/carplay-hosting-plan.md`, "What gets the phone to connect"):
- declare `0x4301` CarPlayStartSession (sent) and `0x4300`
  CarPlayAvailability (received) in identification;
- the phone sends `0x4300` (75 bytes, wired available = 1);
- we answer `0x4301` with our link-local address, port 7000, our MAC as
  device id, a public key (placeholder for now) and a source version.

Nobody had shown this working on a role-switched gadget; it does.

**Then, on the bench:**
1. the phone sends a neighbour solicitation for our address (we answer);
2. it opens TCP to port 7000: 8 SYNs while nothing listened;
3. with a minimal TCP responder, the connection is established and the
   first request is **`POST /pair-setup RTSP/1.0`** (278 bytes,
   `application/x-…` body);
4. we don't answer yet, so it closes and retries once.

Side notes: the phone's time arrives in `4E0B` and decodes correctly
(`2026-11-27 20:22:11`, UTC−7). With no DHCP answer the phone eventually
self-assigns `169.254.x.x`; IPv6 is the path that matters.

**Direction:** stock `carplay.mod` hosting is parked. Its licence check
(`/dev/spinor2` ioctl 9) is a handshake against a secret key in the vendor
kernel, and video breaks without it; satisfying it would mean reproducing
that secret (`docs/carplay-hosting-plan.md` §1). We write our own receiver.

**Next:** pairing. `pair-setup` is SRP-6a (3072-bit, SHA-512) with Ed25519
and ChaCha20-Poly1305, then `pair-verify` (X25519), then MFi-SAP signed by
our MFi chip. That needs a bignum modexp and a small crypto library, a real
step up from the bench tests so far.

## 2026-11-27 (late): paired, authenticated, and the phone asks for a session

Our own receiver code now gets through everything before the session itself:

| Step | Result on the bench |
|---|---|
| pair-setup M1–M6 (SRP-6a, PIN 3939) | phone's PIN proof accepted, long-term keys exchanged |
| pair-verify (X25519, Ed25519) | VERIFIED in 37 ms |
| encrypted control channel | phone's frames decrypt, ours are accepted (0 bad) |
| auth-setup (MFi-SAP) | MFi chip signs SHA-256 of the session keys in 472 ms; phone accepts |
| next request | `SETUP rtsp://fe80::f1:33ff:fe00:2/…` (binary plist) |

**What it took:**
- `bn.c`: a 3072-bit Montgomery bignum, written for this project.
- `srp.c`: SRP-6a, with its group prime checked against RFC 3526's formula.
- `pair.c`: TLV8 pair-setup and pair-verify.
- `hashes.c`: SHA-1, SHA-256 and AES-128-CTR.
- Monocypher 4.0.2, vendored unmodified (BSD-2/CC0), for X25519, Ed25519, SHA-512/HKDF and ChaCha20-Poly1305.
- Each piece is tested on the Mac against independent Python implementations (`tools/fel/dram/test/`). There's also a known-answer self-test on the device.

**Two lessons:**
- **The D-cache.** The first on-device pairing took **6 s** for one SRP step, and the phone gave up. Under FEL the D-cache is off. With `dcache_enable()` (USB here is PIO, and the screen already flushes), plus precomputing the SRP verifier at boot, pair-verify takes 37 ms.
- **The phone's first pair-setup message** is `00 01 00 06 01 01` (method 0, state 1, no transient flag), sent as `application/x-apple-binary-plist` even though the body is TLV8.

**Next:** SETUP / RECORD (binary plists), then the screen stream and H.264.

## 2026-11-27 (night): the iPhone streams its CarPlay screen to our firmware

With `docs/carplay-session.md` implemented, the whole session runs:

`AUTH SETUP1 INFO REC CMD S110 FB`

| Item | On the bench |
|---|---|
| connections | control (7000), event channel (7001, the phone connects back), screen (7002) |
| `/info` | accepted: our 1280×720 display, one view area, touch descriptor, no audio |
| screen config | `avcC`, **H.264 High profile, level 3.1, 1280×720** (parsed from the SPS) |
| first frame | 135 ms after SETUP 110 |
| one minute of streaming | 1,043 frames decrypted (9.9 MB, about 17 fps while idle), 2 bad, 1 counter resync |

**The screen stream:**
- Each message has a 128-byte header.
- The frames are ChaCha20-Poly1305, with that header as the AAD.
- The key is HKDF over the pair-verify secret with `DataStream-Salt<streamConnectionID>`. The ID is above 2⁶³ and is printed unsigned.

**Counter resync.** In the first run we kept counting while the phone's frame counter jumped: 213 good, then every frame failed. Now the counter restarts with each config message, and a failed frame tries a few nearby counters before giving up.

**Not used yet:**
- The phone never sent a timing packet (`ntp 0`).
- It never sent anything on the event channel.
- Audio was left out of SETUP and never came.

All of this is tested on the Mac with a real x264 stream (`tools/fel/dram/test/session_check.py`).

**Next:** decode the H.264 on the Cedar VE (`docs/video-decode.md`) and show it on the panel, then touch, then audio.

## 2026-11-28: the video engine answers

**Stage 1 of hardware H.264 decoding** (`tools/fel/dram/vdectest.c`, see `docs/video-decode.md` §4.7).

**Video engine bring-up:**
- **Clocks:** the engine is clocked at 400 MHz (PLL_PERI0_2X / 3) and out of reset.
- **ID:** it is the new-style IP. `0xF0` reads `0x16670040`, so the real ID is in `0xE0:0xE4`: **`0x1301000010210`**.
- **Registers:** the H.264 block's registers take writes.

**Converting and rotating on the CPU is too slow for video:**
- It takes 63 ms per 1280×720 frame even with the D-cache on, which is fine for a still frame but not for 30 fps.
- The real path is the display engine's video layer, where the hardware does the colour conversion.

## 2026-11-28: first H.264 frame decoded in hardware

Stage 2 (`tools/fel/dram/h264test.c`, with `h264.c` for the header parser and `ve.c` for the video engine driver). Two 1280×720 IDR frames from x264 both decoded on the first configuration tried, matching ffmpeg's decode exactly at every sample point:

| Frame | Decode time |
|---|---|
| Baseline / CAVLC | 3.1 ms |
| High / CABAC | 3.5 ms |

The decoded test pattern showed correctly on the panel.

The parser was verified first against ffmpeg's `trace_headers`: 151/151 headers matched across five streams. The configuration came from the Linux cedrus driver's facts: VLD starting at the NAL header, DDR mode 3, physical addresses. It held on this chip unchanged.

**Next:** P-frame sequences (reference frame management), then the live CarPlay stream.

## 2026-11-28: H.264 frame sequences decode bit-exact

`h264dec.c` adds the sequence logic on top of the VE driver:
- POC types 0 and 2;
- reference marking (sliding window and MMCO);
- P/B reference lists, including list modification;
- frame slots.

Two 24-frame x264 clips decode with every frame matching ffmpeg:
- High P-frames with weighted prediction, 3.6 ms per 720p frame;
- Main B-frames with 2 slices per frame.

The one bug was the weighted-prediction table layout in the VE's SRAM. It is all luma entries, then all chroma, not interleaved per reference. It was found by dumping decoded frames over FEL and diffing them against ffmpeg on the Mac.

**Next:** the display engine's video layer, so frames reach the panel without the 63 ms CPU colour conversion.

## 2026-11-28: CarPlay on the screen

The iPhone's CarPlay UI is on the head unit's panel, all on our own firmware. The chain:

1. USB role switch;
2. iAP2 and MFi authentication;
3. NCM networking;
4. pairing and encryption;
5. the RTSP session;
6. decrypting the H.264 screen stream;
7. decoding it on the Cedar VE (`h264dec.c`);
8. rotating it 90° on the CPU;
9. showing it on the DE2 video layer (`video.c`, with the hardware CSC), under our translucent ARGB status strip.

The live UI updates (track changes, maps), with 0 decode errors.

**First run: about 3 fps.** The iPhone `main()` never turned on the D-cache (only the Mac self-test one did), so the rotate took 227 ms instead of 17 ms. The fix turns the cache on, redraws the status strip in place instead of full redraws with a flip, and adds a 3 s no-frames timeout that drops back to the status screen (unplugging used to freeze the last frame).

**Touch is next.** The HID device is already declared in `/info`.

**Later the same day: the speed fix ran at 25 fps (992 frames, 0 errors), and touch works.** The GT911's points become our 2-finger HID report. Each report goes to the phone as `POST /command {type: hidSendReport, uuid, hidReport}` on the encrypted event channel, polled every 8 ms. On the bench, taps, drags and pinch all land correctly with no coordinate correction. The panel's touch coordinates map straight onto the 1280×720 CarPlay screen. Next: audio.

**Audio works.** The phone takes our PCM-only offer (48 kHz 16-bit stereo, format `0x8000`) for main audio. RTP over UDP decrypts with no failures; the samples are big-endian. They go into per-stream FIFOs in `audio.c`, then through the F133 codec and BD3702 input 0 to the rear RCA. On the bench, music plays through the iMic, and track skipping and scrubbing respond normally.

Two things the first try taught us:
- **The phone sends about 330 ms ahead.** That filled the 341 ms FIFO and dropped audio. The FIFO is now 1.37 s and sits steady at about 330 ms.
- **A tone played at power-up is lost.** The headphone driver's 1.2 s anti-pop ramp swallows it.

**Level at the iMic is low, as it was for radio and Bluetooth.** Expect to need the Mac's input gain up; it isn't a CarPlay issue.

## 2026-11-28: CarPlay in the main firmware, booting from flash

`carplaytest.c` became a module (`carplay.c`/`carplay.h`: `carplay_init`, `carplay_poll`, `carplay_state`), and `app.c` runs it in its main loop. `carplaytest.c` is now a thin FEL wrapper that keeps the diagnostic screen.

**Bench, booted from NOR (stage two `app2.s2`, 172,604 bytes at `0xD20000`):**
- Our home screen comes up with the radio; plugging in the iPhone brings CarPlay within a few seconds.
- The knob is volume, with a translucent overlay.
- The knob push (MCU key `0x02`) mutes; home (`0x09`) toggles the stats strip.
- Unplugging returns to the radio at once.
- Replugging brings CarPlay straight back.

**Lessons:**
- **Interrupts off at start.** Under FEL the boot ROM's USB interrupt handler took USB0 from the app once CarPlay used it (radio kept playing, white screen).
- **Cold USB0.** USB0 needs its own clocks when booted from NOR: CCU `0xA70` bits 31/30, `0xA8C` bits 8/24, PHY `0x410`/`0x420`. That set-up worked the first time.
- **Frames only on change.** The phone sends screen frames only when the screen changes. A 3 s no-frame timeout flipped a still home screen back to the radio every ~10 s. The video now lasts as long as the screen TCP connection.
- **Unplug.** It's detected from the USB SOF frame counter (`USB0 + 0x54`) stopping for 500 ms, used only once it has been seen ticking. 30 s of silence is the fallback.
- **Keys.** The knob push is `0x02` on this unit, not `0x01`. The phone key sends nothing while CarPlay is up (to look at).

## 2026-11-28 (afternoon): steady CarPlay audio, home button, the microphone found

**Research:** three agents ran at once, reading only files and stock dumps; nothing touched the hardware.

**Audio dropout fixed (likely cause).** The phone polls `/feedback` about every 2 s; we answered with a bare 200. Both reference receivers instead answer with, for each audio stream:
- `type`, `sampleRate`;
- `streamConnectionID`;
- `timestamp`: NTP time on the phone's clock;
- `timestampRawNs`;
- `sampleTime`: the first RTP timestamp plus (time since the first packet − `audioLatencyMs`) × 48 kHz.

They also send their own 210 timing requests to the phone's `timingPort` (from SETUP #1) every second, and steer an NTP clock with the 211 replies: a step above 128 ms, else 1/8 of the offset. We now do both.

On the bench:
- `sync 105/105`, feedback answered every ~2 s;
- music steady over a long run;
- the phone now sends just in time: about 65 ms ahead, down from 330–460 ms.

Audio gaps over 1 s now log `A0gap`/`A0back` on the strip.

**Home button.** `carplay_show(0)` puts our screens in front (`CP_HIDDEN`) while CarPlay keeps running behind them:
- The session stays up and video keeps decoding, so reference frames stay right. Only the rotate and show are skipped.
- `carplay_show(1)` turns the latest decoded frame and brings the VI layer straight back, with no keyframe request needed.
- The "Media" placeholder tile is now **CarPlay**.
- Home from a page goes to our home screen; home on the home screen goes back to CarPlay.
- The stats strip moved to Settings ("CarPlay stats").

**Audio behind our UI.** Playing CarPlay audio behind our UI chopped:
- First cause: a full redraw every 500 ms for an unchanged status line. Fixed.
- Then a 60 ms start cushion was too thin for redraws, so it went to 200 ms. Still choppy at times.
- So for now our screens are **silent** while CarPlay waits: its packets are dropped and the streams restart on return. The phone doesn't know, so a track keeps running silently.

The real cause is still open: probably the main loop not reading USB during redraws and `display_flip`'s vsync wait.

**Keys on this unit (bench):**

| Key | Code |
|---|---|
| knob push | `0x02` (2026-11-26 notes had `0x01`) |
| home | `0x09` |
| phone | nothing while CarPlay is up |

`0x02` now works as the knob in our UI too.

**Microphone: found on the F133 codec, MIC3 → ADC3** (`micprobe.c`):
- Stock's kernel `audio_rec_control` mode 3 sets MIC3 on, gain 21, ADC3 on, at 16 kHz.
- Settings for our test: ADC3_REG `0x308`: bit 31 ADC3 on, bit 30 preamp, bit 28 single-ended, gain bits 12:8. MICBIAS `0x318`: bit 7.

| Input | Quiet | Talking |
|---|---|---|
| MIC3, single-ended, gain 21, bias on | 127 | 1,515 (×12, with a fan running) |
| MIC1 | 453 | 449 |
| MIC2 | 15 | 14 |

- Differential mode and bias-off were weak.
- Bluetooth hands-free calls use the WB020's own mic, so that path never involves us.
- The "AC108" in `hardware.md` doesn't exist on this board: its DTB node is disabled, and nothing answers at its I2C address.

**Wireless CarPlay, feasibility:**
- The Wi-Fi chip is an **iComm SSV6x5x** (SSV6006 family, SoftMAC) on SDIO MMC1. Its driver and ~146 KB of chip firmware are inside the stock kernel. It is not Realtek.
- Stock runs the access point itself: a hostapd-style WPA2 authenticator, and DHCP on 192.168.25.1.
- The Bluetooth iAP2 path uses the WB020's AT commands:
  - the phone's iAP2 UUID arrives as `UU`;
  - `AT#SP` opens RFCOMM;
  - data comes in as hex `SI` and goes out with `AT#SG`.
- Estimate:
  - Bluetooth iAP2 and SDIO: small;
  - chip bring-up and an access point on a SoftMAC chip: big;
  - roughly 3–5 months in all.
- First step: read the SDIO CCCR/CIS and the chip's marking.

---

## 2026-12-02: all-our-own-bits USB install — stock firmware accepts it and launches the flasher, but the write never lands on our bench

Goal: let someone with a bone-stock unit install our firmware from a FAT32 stick
(`Update/LTTF133.img` — the stock auto-updater), no SPI clip and no vendor image.
A small, inspectable, all-our-own-bytes package the web app could build — a
foothold others can use or fork. Tooling lives in `tools/webflash/`.

**What we proved, and it holds:**
- The stock updater (`/mod/update.mod`, Allwinner sunxi-sprite) does **no
  signature, hash, or encryption** — only the `IMAGEWTY` magic, a CRC32 over the
  DLINFO and MBR maps, the GPT signature, and a 4-byte additive word-sum per
  partition. All four reproduced **byte-for-byte** against the vendor image
  (`validate_against_stock.py`).
- It is self-describing: the write list is a `DLINFO` map *inside* the image,
  which we author. The soft version gate is bypassed when `version.fex` is the
  ASCII string `force_update`.
- `tools/webflash/` builds an image of only our bytes and offline-simulates the
  documented updater loop against a copy of a real NOR dump.

**The bench campaign — 5 USB flashes, full 16 MB backup + FEL recovery ready the
whole time, nothing damaged:**

| # | image | result |
|---|---|---|
| 1 | stock 3-partition table, DLINFO names `HUFW1`/`HUFW2` | "APP Update 0%", spun forever, nothing written — the names matched no partition in the table |
| 2–3 | 5-partition table carving our gaps; (3) also carried a boot0 item | ~4–5 s, nothing written; the boot0 item made no difference |
| 4 | 5-partition table + a `UDISK` entry (a name present in *both* tables) | ~4–5 s, `UDISK` not written either |
| 5 | **vendor-exact** `bootA`+`ROOTFS` (the vendor's own bytes, item names, DLINFO), our boot0 kept | ~4–5 s, nothing written — the control |

**Three reverse-engineering passes narrowed it to one place.**
- *update.mod's format and worker loop:* fully traced; our image satisfies every
  check it makes. There is no repartition-refusal check — a modified table is not
  rejected by the module.
- *The app trigger (`/apps/init.axf`):* its only pre-flash gates are "the file
  exists" and the `force_update` version check (`check_img`). Our image passes
  both. The `Config.ini` write we kept seeing land in `UDISK` is `UpdateConfig`
  running *after* that check passes — i.e. proof the app **decided to update and
  launched the real flasher.** The flash list comes only from our DLINFO; the
  `SCRIPT`/`sys_partition`/`___GPT`/DTB items we omit are consumed by the SD-card
  production tool, not the on-device updater, so dropping them is harmless.

**The decisive control (attempt 5).** A vendor-exact image — the vendor's own
melis + rootfs bytes, its own item subTypes, its own two-entry DLINFO — with only
our boot0 kept so the FEL window survived. It wrote **nothing**, in 4–5 s, exactly
like every image of ours. Afterward `HUFW` was still at `0x120000` and `HUS2` at
`0xD20000`; `ROOTFS` had not even been erased.

**Conclusion.** It was never our image. The stock app accepts it and launches the
flasher; the runtime **write path simply does not execute on this bench unit.**
The USB updater worked on this unit when it was pure stock (your ~30–45 s updates
from before) and stopped after we converted it — patched boot0 selector plus our
stage1/stage2. So the blocker is a property of **our converted unit's runtime**,
not of the deliverable, and it lives below what the binaries can show.

Solved and shippable: the format is fully reverse-engineered, the image is
byte-exact, and **stock firmware accepts it and starts the flash**. Unproven: the
final write landing — because our only unit is the one our own work disturbed.

**Next-step hypotheses (for us or a contributor with a spare unit):**
1. *Most likely.* Our boot0 conversion broke the USB-flash path on *this* unit; a
   pristine stock unit (the real end-user target) still flashes. Test:
   clip-restore to pristine stock, re-run the vendor-exact control, then our image.
2. The NOR write/erase primitive no-ops unless the **running** sys_config reports
   `storage_type == 3`. The stock config says `3`, and "stock mode" tail-calls
   boot0's original loader (so melis boots faithfully) — but confirm the value at
   runtime (serial, or an instrumented stage2).
3. The kernel's `/dev/spinor` logical device may be bounded by the boot-time
   partition map — but that would not explain the in-layout `bootA`/`ROOTFS`/
   `UDISK` writes failing too, so it is either a broader write-disable or an early
   worker abort that is invisible to static RE.
4. **Serial console** (UART on PB6/PB7; the stock config sets `bPrintLog=1`) would
   print the updater's own decisions and the exact failure — the definitive
   instrument, and the honest end of guessing. Parked for the 0.4 mm solder.
5. If our boot0 patch leaves any controller/clock state the SPI *write* path
   depends on, a true stock boot0 would not — which (1) settles directly.

Nothing was ever at risk: boot0 and the FEL window stayed ours on every attempt,
the full 16 MB backup (`stock/nor/pre-usbtest-*.bin`) is the restore point, and
FEL recovery was available throughout.

## 2026-12-08: the boot0 header record cracked — a standalone install needs no vendor bytes (then DRAM bites back)

**Why it mattered.** Stock Melis refuses to boot unless boot0 hands it an 8-byte "header record" (`docs/boot0-handoff.md`). The repo couldn't ship it (vendor bytes), so `mkrecord.py` lifted it from the user's own vendor IMG — meaning even a "standalone" install needed a file from the manufacturer. Cracking the record's derivation makes the install image 100% our bytes.

**Bench session.** FEL-caught the bench unit (`fel-catch.sh` + key-cycle), read the fuses: SID `0x03006200` = `93407400 cc004814 0104551c 18791997`, SID `0x030062e0` = `0`. Known tail: `9d e9 00 00` (`record.h`). An offline crack (`tools/re/crack_record.py` — byte/word XOR, CRC32, sum, direct copies) found nothing: the tail is **not** a simple function of the SID bytes.

**The decode.** Unpacked Melis from a pristine NOR dump (2,240,328 bytes, matching `boot0-handoff.md`) and found the check uses C906 **M-mode/vendor custom-0 instructions** (opcode `0x0b`) that generic objdump, capstone, and Ghidra all render `.insn`. The unlock: the **Xuantie-900 toolchain** decodes them — but only when the ISA is in the ELF attributes. Raw-binary mode shows `.insn`; assembling the check bytes with `riscv64-unknown-elf-gcc -mcpu=c906` stamps `xtheadmemidx`/`xtheadbb`/… into `.riscv.attributes`, then `objdump -D` decodes (`th.lrbu`, `th.srb`, `th.extu`). Ran it on the x86 Ubuntu box "mars".

**The algorithm — cracked and verified.** The check XORs a 16-byte rodata buffer in Melis (**K**, at `0x4000b8f8`; `0xe9` here) and compares `record[+40] = ((SID[0x200]>>8)&0xFF)^K`, `record[+41] = (SID[0x200]&0xFF)^K`, with structural bytes `[+36]=00 [+37]=52 (type 5, count 2) [+38..39]="AW" [+42..43]=00`. Gate: skip if SID `0x200`[15:0]==0; error-4 if SID `0x2e0`[31:24]!=0. Bench SID `0x93407400` + K `0xe9` → `00 52 41 57 9d e9 00 00`, **byte-identical to `record.h`** — and K confirmed independently (rodata XOR), not back-solved. The record is derivable from the chip's own ID + the firmware's own buffer: **no vendor bytes in the install image.**

**Phase 2 — implemented.** `derive_record()` in `tools/fel/boot0/main.c` computes the record at runtime (SID from `0x03006200`, buffer from the unpacked Melis). `record.h` is now optional (dropped from the build). Builds clean; committed.

**First hardware run of boot0 — DRAM bites back.** `boot0-try.sh test` (SRAM under FEL, no flash writes): clocks up (`DRAM CLK = 528 MHz`), but the U-Boot D1 driver's `auto_scan_dram_config` **fails** (`DX0=3/DX1=0`, DRAM 0 MB) and returns cleanly (unit safe in FEL) *before* the derivation. The bench-queue entry-6 boot0 DRAM bug — boot0 was "built, never run."

**The failed fix + the lesson.** Skipped the auto-scan (`SUNXI_DRAM_FIXED_CONFIG`), assuming the fixed config (already equal to xfel's set) was enough. **Wrong** — the scan is DQS-gate *training*; without it `mctl_core_init` waits on untrained DRAM forever and the **chip locked** (USB/FEL gone). Power-cycle recovered it (normal boot; flash untouched). Reverted. xfel's `ddr f133` works with the same numbers because it runs its own 36k-line asm HAL (`mctl_hal.S`), not the U-Boot C driver.

**Where it stands.** The record algorithm — the hard part — is cracked, committed, statically verified. Boot0's **DRAM init** is the separate blocker for an end-to-end hardware boot, with clear options: port xfel's `f133-ddr` HAL, debug the U-Boot DQS scan under FEL, or test a real NOR power-on boot (the scan may pass outside FEL). Parked as a scoped bench-queue task. Nothing was ever at risk — flash untouched, full backups in `stock/nor/`, and the unit came back normal on the key-cycle.

## 2026-12-09: the DRAM blocker falls — our own boot0 cold-boots our firmware from NOR

**The question we inherited.** Yesterday's boot0 died in `auto_scan_dram_config` (`DX0=3/DX1=0`, 0 MB). Was that a FEL-only artifact, or real? Option **(a)** said: test a real NOR power-on — the scan might pass outside FEL.

**Option (a), tested — FALSE.** Built a fel-window-disabled boot0 (so a NOR power-on reaches `dram_init` directly), wrote it via the clip, power-cycled: **dark**. The scan fails on NOR exactly like under FEL. Along the way the bench eliminated every other suspect by experiment: the sharp test (`reset→fel_enter`) cleared setup/`boot0_main`/fel_window; the clock-reorder test cleared clocks; an independent clip read proved FEL writes land byte-correct (`clip[0:0xC000]==boot0.img`); and v2 satisfies the *same* eGON checksum rule, clearing header/checksum. One broken piece left: **our boot0's DRAM init.** (The unit was clip-restored to v2 between each dark test — `restore-v2-20261209.bin` is the staged recovery image.)

**The desk work that pinned it.** Two findings reframed the problem. (1) Stock boot0's own `dram_para` blob at `0x38` is **byte-identical** to xfel's `f133` ddr2 table *and* to our `uboot_shim.h` fixed set — same `dram_clk=528`, `tpr13=0x34000000`, every field. Parameters were never in question. (2) Our vendored `dram_sun20i_d1.c` is **byte-identical to U-Boot mainline** (the only diffs are the shim includes and the DDR2 param override) — no upstream fix we were missing. So: same params, same board, stock's HAL works on every power-on, xfel's copy of that HAL works under FEL, and the U-Boot **C reimplementation** fails in *both* environments. The only variable left standing was the C code itself — a mistranslation of the vendor HAL.

**The fix (option c): run the vendor's own HAL.** Instead of debugging 1400 lines of C against 37k lines of asm, link the HAL directly — `mctl_hal.S`, the exact code stock boot0 runs, compiled from Allwinner's Tina SPL and redistributed by xfel. Glue in `third_party/dram/dram_hal.c`: the HAL's three externals (`sdelay`→our `udelay`, `sys_uart_printf`→our SRAM log via a new `logf_v()` in `lib.c`, `memcpy` from lib) plus the 24-word `dram_para` blob (= stock's, board values not vendor bytes). `init_DRAM` returns size-in-MB (0 on fail), same contract as the C driver, so `sunxi_dram_init()` and `main.c` are unchanged.

**The toolchain wrinkle.** The HAL's `.S` uses T-Head C906 custom instructions (`lrbu`/`srb`/`extu`/`swia`/`ldd`/`lwd`/…) that stock `riscv64-elf-gcc` can't assemble. The Xuantie toolchain lives on the bench box **mars**; the right `-march` there is `rv64gc_xtheadba_xtheadbb_xtheadmemidx_xtheadmempair` (V3.2.0; xfel's `rv64gvxthead` is V2.2.4-only). Assembled `mctl_hal.o` on mars (`.text` just 11.4 KB), copied it back. The Makefile builds the `.o` via `XUANTIE_CC=…`; **both `mctl_hal.S` and `mctl_hal.o` are gitignored** (vendor-derived bytes — same standing rule as `stock/`).

**It works.** Under FEL (`boot0-try.sh test`): `[AUTO DEBUG] single rank and full DQ!` — the auto-scan that failed `DX0=3` now *succeeds* — then `DRAM SIZE = 64 M`, `DRAM simple test OK`, `DRAM 64 MB, 5 ms`. Flashed to NOR over FEL (`boot0-write.sh`, gated on v2, auto-backed-up, verified 48 KB + tail unchanged). Power-cycled: **dark ~3 s (fel-window self-heal) → our firmware's UI.** The standalone path is end-to-end: BROM → our boot0 (vendor-HAL DRAM) → selector → HUFW, with **zero vendor bytes in the image.**

**Also banked.** The `mkimage.py` eGON fix (length `0xC000`, additive checksum over the 48 KB region with the field held at `0x5F0A6C39` — re-confirmed against v2) that had been sitting uncommitted.

**Where it stands / next.** bench-queue entry 6 is **done**. Remaining: the stock-boot end-to-end proof (expect `record derived sid=…` + stock UI), the unresolved "our `fel_enter` doesn't enumerate on NOR" quirk (matters only for the FEL-window recovery tier — the clip is the reliable reflash path regardless), and the in-car unit tests. The unit is healthy on our firmware; `restore-v2-20261209.bin` and the per-step boot0-area backups are the recovery points.

## 2026-12-09 (evening): the stock-fallback path — one real bug fixed, the SID ruled out, and a visibility wall

**Goal.** Prove the *other* half of boot0's job: that the hold-bar "boot stock once" path works — i.e. `load_stock` unpacks Melis, `derive_record` writes the right 8-byte record from the chip's own SID, and stock Melis accepts it and rises. The morning session proved the *ours* half (cold-boot to HUFW); this was the stock half.

**First hardware run of `load_stock` — found a real bug.** The package-header guard bounded the item directory at 512 bytes (`64 + count*368 > 512`), but a 2-item stock package needs 800, so it rejected the *valid* package (`B0_E_PKG`) before reaching the derivation. The directory can run past the 512-byte header into the body (read just below), so the bound is the package `size`, not 512. Fixed (`> size`). This had never run on hardware before — the DRAM blocker masked it until the morning.

**Made the stock path safe + readable.** Added a fallback: if the user explicitly asked for stock (hold-bar writes `GP5_STOCK1`) and `load_stock` fails, boot our firmware instead of parking dark in FEL. `GP5_TRYING` (ours just hung) is deliberately not retried. This turns a stock failure into a readable signal (our UI returns) and keeps the hold-bar recovery from ever bricking to dark.

**The stock proof failed — dark.** With the fix flashed, hold-bar → dark (buttons lit), stayed dark. Because of the new fallback, dark (not our UI) means `load_stock` *succeeded* and jumped to Melis, and **Melis rejected/hung** — pointing at the record.

**Ruled out the SID read.** `derive_record` reads the chip SID at `0x03006200`. Built a diagnostic boot0 hardcoding the bench SID (`0x93407400`), keeping K from the runtime melis. Result: **still dark.** So the runtime SID read is *not* the culprit.

**Proved the rest of the chain offline.** Compiled boot0's *own* `LzmaDec.c` for the host and ran it against the real melis-lzma item in a NOR dump: decoded **2,240,328 bytes** (exact), `opensbi` at +4 (gate ✓), `CHKv1.0` at +28 ✓, **K = 0xe9** ✓, and `derive_record` → **`005241579de90000`**, byte-identical to `record.h`. So the melis unpack, K, gate, and record logic are all correct — with boot0's own decoder, on the real data.

**The visibility wall.** Every link is provably correct, yet Melis dies at NOR-run time, and I cannot observe it: the SRAM log would answer instantly, but the unit hangs after the stock jump, and the FEL window won't enumerate (the morning's open quirk) — and even a *fixed* FEL window wouldn't help, because the failure is in the NOR-run boot, not the FEL-caught boot. The only way to see NOR-run state is to have boot0 write it somewhere the clip can read afterward.

**Where it stands.** The standalone milestone — *our own boot0, zero vendor bytes, cold-boots our firmware from NOR* — is done, proven, committed, pushed. The stock-*fallback* path's record derivation is proven correct offline; what remains is a runtime hang in the NOR-run stock boot that needs a purpose-built logging tool (a small NOR-breadcrumb write in `load_stock`/`start_stock`: SID, record, progress code → a scratch sector, clip-read after the hang). That's tomorrow's focused session. Committed tonight: the header-bound fix and the stock-failure fallback (both real), diagnostic reverted. The bench unit's NOR still holds the *diagnostic* boot0 (hardcoded SID) — it cold-boots HUFW fine; the clean build (`0x98cc80f8`) gets flashed alongside the breadcrumb tool next session.

## 2026-12-30: picking it back up (desk only) — a likely cause for the stock hang, and a safer install

Nothing here has run on hardware. Checklist for the bench: [`session-a.md`](session-a.md).

- **The stock hang.** With the Xuantie disassembler on both sides of the handoff:
  Melis's early console takes the first UART whose clock gate boot0 left open, and
  with none open it computes a base that isn't a UART and polls it with no timeout.
  Stock boot0 switches UART3 on. Ours switched none on. `uart3_init()` now does what
  stock's does. `boot0-try.sh stock` and `stock-nouart` test exactly that difference
  over FEL. Details: [`boot0-handoff.md`](boot0-handoff.md#the-console-uart).
- **A wrong line in our notes.** The call we had down as an "early-FEL check"
  (`0x28c42`) is stock's board init: chip type, voltage and codec trims, clocks.
- **The header record is per chip type, not per unit.**
- **Correction to 2026-12-09:** "zero vendor bytes in the image" was wrong. The DRAM
  HAL linked that day is vendor code, about half of our boot0. The image can't be
  published as it is.
- **Install route.** `mkinstall.py` now defaults to the user's own stock boot0 with
  our FEL window and selector patched in. Built from `LTTF133.img`, it comes out
  byte-identical to the one the bench proved in November. Our own boot0 stays as
  `--boot0 own`, marked experimental.
- **A build trap.** `make -C tools/fel/boot0` with no target only made the HAL file,
  not boot0, so `mkinstall.py` could have shipped a stale one. Fixed.
- **The bench unit's stage two is still the 2026-11-28 build** (172,604 bytes). None
  of the Dec 8 work (audio behind our screens, mic, standby, USB backup) has run yet.
- **Bench scripts run on Linux** now, with `clip-restore.sh` for the
  backup/write/verify round.

## 2026-12-30 (night): our own boot0 starts stock

[Session A](session-a.md), steps 1 to 5. The UART finding above holds on hardware.

- Clip: v2 boot0 back on the flash. Only the 48 KB was written, after two identical
  full reads; a full readback matches `restore-v2-20261209.bin`.
- `boot0-try.sh test`: 64 MB, 2,240,328 bytes, record `005241579de90000`, result 0.
  The boot0 built with the Xuantie gcc on Linux works.
- **`boot0-try.sh stock`: the stock UI came up**, for the first time from our own
  boot0. Radio and Settings work.
- **`boot0-try.sh stock-nouart`: dark**, the FEL device still listed on USB but not
  answering. Same binary, only the UART setup skipped. So that was the hang.
- The Linux bench scripts (`fel-catch.sh`, `boot0-try.sh`) work; every catch was
  first time.
- Still open: the same from the flash, and our boot0's own FEL window.

## 2026-12-30 (late night): **a stock unit installed our firmware from a USB stick**

Bench session B, [bench queue](bench-queue.md) entry 5, on the bench unit clipped back
to exact stock (`after.bin`, full readback matched).

| Stick image | Time | Result |
|---|---|---|
| the vendor's `LTTF133.img`, untouched | 45-60 s | normal update, stock came back (chip not read) |
| ours from `mkupdate.py` (own container, 8 items) | ~5 s | **nothing written**: both areas still stock in two matching reads |
| the vendor's file with our parts swapped in (`graft.py`), boot0 included | ~45 s | **our home screen** |

- After the third, `fel-catch.sh` caught the FEL window and a full read over USB
  (41 s) matched the image: boot0, stock software, stage one, stage two.
- **Correction to 2026-12-02.** "It was never our image" was wrong. The
  "vendor-exact" control was the vendor's payloads in *our* container, so it shared
  our container's fault. The unit wasn't the blocker.
- Not known: which container difference matters. Ours has an image size of 0 in the
  header, a `___VER` item the vendor's lacks, and 8 items instead of 26.
  `sim_flash.py` passes both, so a pass there doesn't show that an image will install.
- `graft.py` keeps the vendor's container, partition table and download map. Stage two
  goes in the zero tail of `DATA_UDISK`; `MELIS_PKG` grows by 8 KB to carry stage one
  and moves to the end of the file; two word sums and the image size are updated.
- **The uninstall stick works too (2026-12-31).** Stock started once from our firmware,
  then the vendor's untouched `LTTF133.img`: 45-60 s, and after a power cycle stock came
  up directly. Seen on the screen; the chip wasn't read afterwards.
- `mkinstall.py` now builds its image with `graft.py`.
- **Second install (2026-12-31), with `mkinstall.py`'s own output:** the December stage two,
  built with the Xuantie gcc, on the unit the uninstall stick had put back to stock. Our
  home screen came up, and again after a power cycle; touch and the UI are good. First run
  of that build on hardware. Its queued features (bench entries 1-4 and 7) are untested.
- Guide for other people: [`install-from-usb.md`](install-from-usb.md).
