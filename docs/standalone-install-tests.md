# Standalone install tests — derived record (2026-12-08)

> **Corrections, 2026-12-30.**
> - **The install isn't free of vendor bytes yet.** The header record is derived,
>   but since 2026-12-09 our boot0 links the vendor's DRAM code (`mctl_hal.S`,
>   about 11 KB of its 23 KB). Don't publish `boot0.img` or an image containing it.
>   A publishable one needs an open DRAM driver that works on this board.
> - **The recommended install is the patched stock boot0**, built on the user's
>   computer from their own `LTTF133.img` (`mkinstall.py`, now the default).
> - **U2 is answered:** the record depends on the chip type (`0x7400`), not the
>   unit. See [`boot0-handoff.md`](boot0-handoff.md#the-header-record-melis-checks).
> - **The stock-boot hang has a likely cause and a fix to test:**
>   [`session-a.md`](session-a.md).

Draft test strategy for making the USB install image **standalone**: 100 % our
own bytes, no vendor `LTTF133.img` required, so an owner never has to ask the
manufacturer for firmware. Status: **not started** — this is the plan.

## The goal and the one blocker

The last vendor-dependent piece is the **8-byte boot0 header record** that stock
Melis checks early and rejects with "hardware error 1/2/3" if it is wrong
([`boot0-handoff.md`](boot0-handoff.md), "The header record Melis checks").
Today [`mkrecord.py`](../tools/fel/boot0/mkrecord.py) lifts those 8 bytes out of
the vendor image the user obtains from the manufacturer, and
[`tools/webflash/mkinstall.py`](../tools/webflash/mkinstall.py) builds the stick
from it.

**Option 2 (this strategy):** instead of extracting the record, **our boot0
derives it from the chip's own ID fuses at boot**. The record's SID-derived
bytes (`9d e9 00 00` on this family) come from the chip's Security-ID fuses
(SID at `0x03006200` / `0x030062e0`). If that record is a pure function of SID,
our boot0 can compute it live, hand stock Melis a correct record, and the
install image carries **no vendor bytes at all** — no manufacturer image, no
per-unit data, nothing published that isn't ours.

This is the cleanest legal position we have: the derivation *algorithm* is
knowledge (reverse-engineered, like the format specs we already publish), not a
vendor blob. It also sidesteps the manufacturer's distribution control (they ask
for proof of purchase before emailing an IMG) because there is nothing of
theirs in the box to distribute. See [`legal-and-scope.md`](legal-and-scope.md).

> Scope note: the record only matters if we keep **stock Melis** (the
> CarPlay/AA path). A pure open-firmware build needs no record. This strategy is
> for the keep-stock-Melis install.

## Hypotheses, and what would falsify them

| # | Hypothesis | Falsified if… |
|---|---|---|
| **H1** | The record is a deterministic function of the chip's SID fuses, identical across F133-family units. | Two units show different SIDs yet the same known record, or the record carries version-specific data beyond SID. |
| **H2** | A boot0 that reads SID and writes the derived record boots stock Melis with no "hardware error". | Stock rejects the derived record on a unit whose SID matches the reference. |
| **H3** | The stock updater writes our all-our-bytes image on a **pristine** unit ([issue #20](https://github.com/DavidClawson/headunit-toolkit/issues/20), [bench-queue](bench-queue.md) entry 5). | The updater accepts and launches our image but writes nothing on a pristine unit — then the blocker is not the conversion, and we need deeper RE or a FEL-only install. |

## Unknowns to settle first

| # | Question | How to answer | Where |
|---|---|---|---|
| **U1** | What is the SID → record transform? | *Partially answered by static RE* — see [findings](#static-re-findings-on-the-record-check-2026-12-08): it's a 16-round XOR hash of SID, gated on `0x03006200`, and the tail is **not** a baked constant. Remaining: crack the T-Head instructions (static) or confirm empirically with `xfel sid` (bench). | bench |
| **U2** | Is the record family-constant across units? | Compare SID + record on two units. | bench + in-car |
| **U3** | Is the record version-stable across firmware versions? | Compare across versions (two units, or community reports). | bench / community |
| **U4** | Does the stock updater work on a pristine unit? | Stick install on a pristine unit. | in-car (driveway) |

## Test units and roles

| Unit | State | Role |
|---|---|---|
| **Bench / mule** | converted (our boot0), full backups in `stock/nor/` | dev mule; restore-to-pristine; reverse U1 |
| **In-car (family)** | pristine stock, in the driveway for a day | independent check (U2); issue #20 (U4); quick confirmation |
| **Community tester #1** | similar device (early GitHub issue) | cross-model check (U3); first row of the confirmed-versions list |

The in-car unit is reachable by front USB + key power without pulling it from
the dash, which is enough for a stick install, an FEL-window catch, and the
auto-backup. First FEL contact on a *pristine* unit still needs the clip's
erase-first-4 KB step ([`tools/fel/README.md`](../tools/fel/README.md)) — but
the Option 2 end-to-end test does not need that: install via stick, watch
whether stock boots, read SID afterward through the FEL window.

## Phased plan

### Phase 0 — prerequisites (no writes)
1. **Version check.** Read the firmware version on both units' stock Settings
   screen (no tools). Record both. A mismatch matters for U3 and for whether
   the bench backup is a valid clip-restore source for the in-car unit.
2. **Backup source.** Bench already has `stock/nor/pre-fel-*.bin`. For in-car,
   decide: take a pre-install NOR backup (needs clip/FEL) **or** rely on the
   version-matched bench backup as the clip-restore source. The version check
   above is what makes the latter credible.
3. **Kit.** `xfel` built, laptop, USB cable with VBUS cut, a FAT32 stick with
   ≥17 MB free.

### Phase 1 — reverse the derivation (bench, no risky writes)

Tooling on this branch: [`tools/re/melis_check.py`](../tools/re/melis_check.py)
reproduces the static analysis in one command (no hardware);
[`tools/re/crack_record.py`](../tools/re/crack_record.py) tests candidate
transforms offline against a bench SID read.

1. **Reproduce the check** on your own dump/image:
   `python3 tools/re/melis_check.py disasm stock/nor/dump1.bin` — confirms the
   check logic, the SID getters (`0x03006200` / `0x030062e0`), and that the
   tail is **not** a baked constant.
2. **Read the bench fuses** over FEL: `xfel sid` (or read `0x03006200` /
   `0x030062e0` directly). Record the bytes.
3. **Crack the transform offline:**
   `python3 tools/re/crack_record.py --sid <hex>` against the known tail
   `9de90000` ([`record.h`](../tools/fel/boot0/record.h)). It tries byte-wise
   XOR, word XOR, CRC32, byte-sum and direct copies — the 16-round XOR loop
   points at a checksum first.
4. **Gate:** the computed record must match the known record
   `00 52 41 57 9d e9 00 00` byte-for-byte before we build anything. If no
   simple transform matches, the T-Head hash is non-trivial → static decode
   (see findings) or a boot-loop test; if it's a hidden secret, fall back to
   **Option 1** (read the record from the user's own unit over FEL — still no
   redistribution, still no manufacturer).

### Phase 2 — build + validate the Option 2 boot0 (bench)
1. Implement the derivation in boot0: read SID at boot, compute the record,
   write it to the Melis header at `+36` before the jump
   ([`boot0-handoff.md`](boot0-handoff.md), "What a replacement needs").
2. Restore the bench to pristine stock (`xfel spinor write 0 <stock boot0>`).
3. Install our boot0 + stages over FEL (`boot0-write.sh`, `fw-write.sh`).
4. Confirm: stock Melis boots (**no "hardware error"**), our firmware boots,
   and the fallbacks fire — watchdog→stock, hold-status-bar 3 s→stock once,
   3 s FEL window every boot.
5. Run the applicable [bench-queue](bench-queue.md) entries (5/6/7) and the
   `boot0-try.sh` steps.

### Phase 3 — in-car confirmation (driveway)
1. Version check the in-car unit (Phase 0); note any delta from bench.
2. **Stick install (this is the issue #20 test):** insert the stick with our
   image, key-cycle, wait ~2 min. If the updater writes → **U4/H3 confirmed**.
   If it writes nothing → the blocker is not the conversion; report and stop.
3. If installed: confirm stock boots on the second unit (**U2/H2**), and the
   auto-backup writes `FLASH00.BIN` with the stick left in the port.
4. **Rehearse recovery:** key-cycle → catch the FEL window → confirm the
   reflash path works from the laptop.
5. Worst case (defective boot0, no FEL window): clip + restore from the
   version-matched bench backup. This is why the Phase 0 version check matters.

### Phase 4 — community test (tester #1)
1. Recruit the GitHub-issue tester. **Verify platform markers first** — F133 /
   D1s, the panel, the AB5301 front MCU, the record shape — before he flashes;
   "probably the same hardware" is not "confirmed."
2. Hand him: the all-our-bytes image builder, the recovery doc, and the backup
   prerequisite.
3. He reports back: **version + SID + whether the derived record worked +
   result** (and reflashes stock if needed).
4. Add the result to the confirmed-versions list below.

## Static-RE findings on the record check (2026-12-08)

Pulled `melis-lzma` out of a pristine NOR dump (`stock/nor/dump1.bin`), LZMA-alone
decoded → **2,240,328 bytes** (matches `boot0-handoff.md`), and disassembled the
check with `riscv64-elf-objdump`. Partial but decisive results on **U1**:

**Check logic** (function @ `0x4000aaec`; record read @ `0x4000ab18`):

| Step | Address | Condition | Outcome |
|---|---|---|---|
| 1 | `0x4000ab30` | `*(u32*)0x030062e0 != 0` | **hardware error 4** — a fuse *precondition*: that word must read 0 |
| 2 | `0x4000ab56` | a gate value derived from SID `0x03006200` == 0 | **the record check is skipped** (returns success) |
| 3 | `0x4000ab62` | `record[+38..39] != 0x5741` ("AW"), or count `record[+37] & 0xF` > 4 | **hardware error 1** |
| 4 | `0x4000ab8a` | type `record[+37] & 0xF0` != `0x50` | **hardware error 2** |
| 5 | `0x4000abc6` | `record[+40..]` != expected value | **hardware error 3** |

- **SID getters:** `0x40003ece` returns `*(u32*)0x03006200`; `0x40003eec`
  returns `*(u32*)0x030062e0`. Both are a plain `lw` from the fuse registers —
  our boot0 reads them the same way (`carplay.c` already reads `0x03006200` as
  four LE words → `sid[16]`).
- **The tail is a hash, not a direct read.** The `record[+40..]` comparison is a
  **16-round XOR accumulation** (`0x4000abe6`–`0x4000ac26`); the expected value
  is computed from SID at check time.
- **Option 2's premise is confirmed:** the known tail `9d e9 00 00` appears
  **nowhere** in the 2.2 MB image — there is no vendor constant to extract. A
  boot0 that computes the same hash from SID will pass. The structural bytes are
  fixed (`00 52 41 57`: type 5, count 2, "AW"); only the 4-byte tail is
  chip-derived.
- **Gate (step 2) is a curiosity:** if the SID `0x03006200`-derived gate reads
  0, stock skips the record check entirely. It's a chip fuse we can't change, so
  we can't rely on it — but it explains why a record might "not matter" on some
  boards.

**Blocker:** the hash loop and gate use **T-Head custom-0 instructions**
(opcode `0x0b` — `0x8106ce0b`, `0x80b7460b`, `0x0067560b`, `0x3c05378b`, …) that
the generic `riscv64-elf-objdump` renders as `.insn`. The exact hash function is
still unknown.

**To finish U1, either:**
1. **Static** — decode the T-Head custom-0 instructions. Checked on this
   machine: Ghidra 12.1.2 ships only the stock `RISCV` processor (no T-Head /
   C906 spec), and `llvm-objdump` won't read raw binary at all — so this needs
   the **Allwinner D1 SDK `riscv64-elf-objdump` built with XThead**, or a Ghidra
   T-Head `.sinc` written from the C906 manual. Manual bit-reading already
   confirms the loop instruction `0x8106ce0b` writes `t3`: the hash accumulates
   a per-round value and XORs it — a checksum structure, as `crack_record.py`
   assumes.
2. **Empirical (bench)** — [`tools/re/crack_record.py`](../tools/re/crack_record.py):
   `xfel sid` → feed the bytes → it tests byte-wise XOR, word XOR, CRC32,
   byte-sum and direct copies against the known tail `9de90000`
   ([`record.h`](../tools/fel/boot0/record.h)). A match names the hash; no match
   means it's non-trivial (→ path 1, or a boot-loop test).

Either path is bounded: only 4 tail bytes are unknown, and the check **fails
safe** (a wrong tail → "hardware error 3" → recoverable through the FEL window,
not a brick).

### Bench session 2026-12-08 — SID read, simple-crack refuted

FEL-caught the bench unit through the boot0 window (`fel-catch.sh`) and read the
fuses:

- `0x03006200` = `93407400 cc004814 0104551c 18791997` (four words)
- `0x030062e0` = `00000000` (the error-4 precondition holds — stock boots)

`crack_record.py --sid 93407400cc0048140104551c18791997 --tail 9de90000`:
**no simple transform matched** (byte/word XOR, CRC32, byte-sum, direct copy).
The tail is a non-trivial **T-Head hash**, as the `.insn` loop indicated — the
offline simple-guess route is refuted. Cracking U1 now needs those T-Head
custom-0 instructions decoded (static path: the Allwinner D1 SDK objdump with
XThead, or a Ghidra T-Head spec).

Still open: **whether the SID is family-constant.** Compare the in-car unit's
`0x03006200` — if it matches `93407400 …`, the record is universal (a constant
for the family) and the derivation is a formality; if it differs, the record is
per-chip and the hash *must* be reversed.

## U1 cracked + Phase 2 implemented (2026-12-08)

**The crack.** The Xuantie-900 toolchain (T-Head's official binutils) decodes the
custom-0 instructions — but only when the ISA is in the ELF attributes. Raw-binary
mode shows `.insn`; assembling the check bytes with `riscv64-unknown-elf-gcc
-mcpu=c906` stamps `xtheadmemidx`/`xtheadbb`/… into `.riscv.attributes`, and then
`objdump -D` decodes them (`th.lrbu`, `th.srb`, `th.extu`, …). Unpack via
[`tools/re/melis_check.py`](../tools/re/melis_check.py); the ELF-attribute step is
a few lines on any Linux x86 box.

**The algorithm.** The check XORs a 16-byte rodata buffer in Melis (call it K) and
compares `record[+40+i]` against the bytes of SID `0x03006200` XOR K:

- `record[+40] = ((SID[0x200] >> 8) & 0xFF) ^ K`
- `record[+41] = ( SID[0x200]        & 0xFF) ^ K`
- structural: `[+36]=00  [+37]=52 (type 5, count 2)  [+38..39]="AW"  [+42..43]=00`
- K = XOR of the 16 bytes at Melis `0x4000b8f8` (= `0xe9` in this firmware)

The gate is `th.extu` of SID `0x200`[15:0]; error-4 is `th.extu` of SID `0x2e0`[31:24].

**Verified.** Bench SID `0x200` = `0x93407400`, K = `0xe9` → record
`00 52 41 57 9d e9 00 00`, byte-identical to `record.h`. K is confirmed
*independently* (the rodata XOR), not back-solved from the record.

**Phase 2 — implemented.** [`tools/fel/boot0/main.c`](../tools/fel/boot0/main.c)
now derives the record at runtime (`derive_record()`): it reads SID from `0x03006200`
and the buffer from the already-unpacked Melis, computes the record, and writes it to
the header before the jump. **The record is no longer a vendor byte in boot0** — `record.h` is now
optional (dropped from the build's HDR list). Builds clean.

**Bench finding — the DRAM blocker.** First hardware run of boot0 (`boot0-try.sh
test`): clocks come up (`DRAM CLK = 528 MHz`), but the U-Boot D1 driver's
`auto_scan_dram_config` FAILS ("auto scan dram rank & width failed", `DX0=3/DX1=0`,
DRAM 0 MB). boot0 returns cleanly (unit safe in FEL, nothing written) *before*
reaching the derivation. A boot0 bug (bench-queue entry 6 — never hardware-run),
**not** a derivation problem. **Tried and rejected:** skipping the auto-scan
(`SUNXI_DRAM_FIXED_CONFIG`, trusting the fixed config that already equals xfel's set)
— the scan is DQS-gate *training*, so skipping it leaves DRAM untrained and
`mctl_core_init` hangs (chip locked; power-cycle recovered; reverted). xfel's
`ddr f133` works with the same numbers because it runs its own 36k-line asm HAL
(`mctl_hal.S`), not the U-Boot C driver.

**Resolved 2026-12-09 — the NOR test disproven, the HAL port landed.** A NOR
power-on test (fel-window disabled, written via clip) stayed dark: the scan fails
on real NOR too, so it was never a FEL-only artifact (option **(c)** above, the
"may pass outside FEL" guess, is **false**). Desk analysis then pinned the cause:
stock boot0's `dram_para` (at `0x38`) is byte-identical to xfel's ddr2 table and
to our fixed set, and our vendored C driver is byte-identical to U-Boot mainline —
params and upstream code both exonerated, leaving the C *translation* of the
vendor HAL as the bug (it failed `DX0=3/DX1=0` where the asm succeeds). The fix:
link the vendor HAL (`mctl_hal.S`) directly instead of the C driver (glue
`third_party/dram/dram_hal.c`; assembled with the Xuantie toolchain on mars,
`mctl_hal.S`/`.o` gitignored as vendor-derived). Under FEL the HAL reports
`single rank and full DQ`, **64 MB**, simple-write-test OK; flashed to NOR, the
unit cold-boots to our UI. bench-queue entry 6 is **done**.

## Recovery ladder — the honest "can't brick" picture

| Tier | Recovery | Works when… | Needs |
|---|---|---|---|
| 1 | boot0 fallbacks: watchdog→stock, hold bar 3 s→stock once, FEL window | our *firmware* fails, boot0 alive | nothing |
| 2 | auto-backup `FLASH00.BIN` to the stick on first boot | post-install state, restorable via FEL | stick in port |
| 3 | FEL reflash from PC through the boot0 window | boot0 alive, stages/boot0 bad | USB cable |
| 4 | clip + NOR-dump restore | **boot0 itself corrupt** | SOIC-8 clip + Pico |

- Both install paths verify the boot0 write byte-for-byte, so Tier 4 is a rare
  tail, not a normal failure.
- Tier 4 needs a **stock-boot0 source**: the version-matched bench backup, the
  unit's own pre-install backup, or the vendor image. `FLASH00.BIN` contains
  *our* boot0, so it cannot restore stock. **The backup prerequisite is what
  makes even Tier 4 recoverable** — and it needs FEL/clip on a pristine unit,
  which self-selects testers who already have that capability.

## Confirmed-versions list (community output)

| Model | Firmware version | Unit SID (truncated) | Derived record OK? | Tester | Notes |
|---|---|---|---|---|---|
| JOY-W022 | (bench) | … | pending | david | bench unit |
| JOY-W022 | (in-car) | … | pending | david | driveway test |

Naming a version as confirmed-working is **knowledge** and fine to publish;
hosting or shipping that version's IMG is **not**. The list aggregates the
"version + SID + result" reports.

## Legal / scope

- (Not true yet, see the corrections at the top.) The install image is **100 % our bytes**; the derivation is knowledge, not a
  vendor blob. No vendor firmware is redistributed. This does not implicate the
  manufacturer's proof-of-purchase distribution control, because nothing of
  theirs is in the package.
- This **revisits** [`legal-and-scope.md`](legal-and-scope.md)'s "we publish no
  install image" decision (2026-12-08). An Option 2 image carries no record, so
  it arguably does not cross that line — but make the policy change consciously
  and update that doc rather than drifting into it.
- Standing caveat from that doc: have a lawyer review the firmware EULA and the
  distribution model before publishing.

## Status

- [ ] Phase 0 — version check + backup source decided
- [x] Phase 1 — U1 cracked: record algorithm reversed + verified against the bench
  record (Xuantie objdump via the ELF-attribute trick — see "U1 cracked" above)
- [~] Phase 2 — `derive_record()` implemented in boot0; the DRAM blocker is
  **resolved** (bench-queue entry 6 done): boot0 runs the vendor HAL and
  **cold-boots our firmware from NOR** (2026-12-09, the standalone milestone).
  Stock-fallback path (hold-bar → stock): fixed a package-header bound bug, added
  a safe fallback (stock fail → boot ours, never dark). The record chain (melis
  unpack, K, gate, derive logic) is **proven correct offline** with boot0's own
  decoder — 2,240,328 bytes, K=0xe9, record `005241579de90000` == `record.h` — and
  the runtime SID read is **ruled out** (hardcoded SID → still dark). Remaining:
  the NOR-run stock boot hangs (Melis dark after a clean `load_stock`); diagnosing
  it needs NOR-breadcrumb logging, since the SRAM log is unreachable (unit hangs
  post-jump; the FEL window won't enumerate). Detail: devlog 2026-12-09 (evening).
- [ ] Phase 3 — in-car stick install + recovery rehearsal
- [ ] Phase 4 — community tester #1 recruited, first list row added
