# Bench session A: recover the unit, then find out why stock hangs

> **Steps 1 to 5 done, 2026-12-30: the missing UART was the cause.** With UART3 on,
> our boot0 started stock over FEL; without it, dark. Results at the bottom. Step 6
> (the same from the flash) hasn't been run.

**Goal.** Put the bench unit back to a state with a working USB recovery window,
then test one idea: stock hangs under our own boot0 because no UART is on
([`boot0-handoff.md`](boot0-handoff.md#the-console-uart)). Written 2026-12-30.

Steps 1 to 5 write the flash once, in step 1, with the clip. Step 6 is optional
and writes it again.

**Stop and note what you see if a step doesn't match "Expect".** After step 1,
power-cycling gets back to a normal boot as long as you haven't done step 6.

## You need

- Bench unit and 12 V supply, the Pico with `pico-serprog`, the SOIC-8 clip
- The USB cable with its **VBUS (red) wire cut**, for the unit's front port
- An iPhone, for a quick CarPlay check in step 4 (optional)

## 0. Computer, once

**Linux:** `xfel` is built at `~/src/xfel/xfel`. These need your password:

```sh
sudo apt install flashrom
sudo cp ~/src/xfel/99-xfel.rules /etc/udev/rules.d/ && sudo udevadm control --reload
```

**Mac:** `git pull` this branch, then `make -C tools/fel/boot0`. Copy
`stock/nor/restore-v2-20261209.bin` over if it isn't there.

All commands run from the top of the repo.

- [ ] `grep -c stock-nouart tools/fel/boot0-try.sh` prints `3` (right branch)
- [ ] `strings tools/fel/boot0/boot0.bin | grep UART_BGR` prints a line (new boot0 is built)

## 1. Clip: back to the boot0 with the working recovery window

The flash still holds the diagnostic boot0 from 9 December. Its FEL window
doesn't work and `boot0-write.sh` refuses to replace it, so this needs the clip.

- [ ] **12 V unplugged.** Clip on, red wire at pin 1, all eight contacts on legs
- [ ] Plug in the Pico, then `tools/fel/clip-wait.sh`. Expect: `chip found`
- [ ] `tools/fel/clip-restore.sh stock/nor/restore-v2-20261209.bin`

It backs the chip up first (two reads that must match), writes, then reads back.
Expect `image's boot0: stock + FEL window + selector (v2)` at the start and
`MATCHES` at the end. **If it says anything else, don't power on.**

- [ ] Unplug the Pico, **take the clip off**, connect 12 V

Expect: dark for a few seconds, then our home screen.

- [ ] Hold the status bar for 3 s. Expect: the **stock** UI. This shows stock itself
      is healthy before we test our loader
- [ ] Power-cycle. Expect: our home screen again

## 2. Catch the recovery window

This is a **fresh catch**. Steps 3, 4 and 5 each start with one.

- [ ] 12 V off. Front port to the computer with the VBUS-cut cable
- [ ] `tools/fel/fel-catch.sh`, then 12 V on. Expect: `caught FEL`, screen dark

Don't run `xfel ddr`: our boot0 has to bring the memory up itself.

## 3. Our boot0's groundwork

The boot0 was rebuilt with a different compiler on 30 December, so check it first.

- [ ] `tools/fel/boot0-try.sh test`

Expect the log to include all of these:

```
DRAM 64 MB
stock: unpacked 2240328 bytes
stock: record derived sid=93407400 -> 005241579de90000
test: result 0
```

## 4. Stock, with the UART on

- [ ] Fresh catch (step 2)
- [ ] `tools/fel/boot0-try.sh stock`. The USB link drops; watch the screen for 60 s

Expect: **the stock UI comes up.** That would be the first time our own boot0 has
started stock.

- [ ] If it does: radio plays, Settings opens, CarPlay starts

## 5. The same, with no UART on

The same program, minus only the UART setup. Without this step, a pass in step 4
could have another cause.

- [ ] Fresh catch (step 2)
- [ ] `tools/fel/boot0-try.sh stock-nouart`. Watch for 60 s. Expect: **stays dark**
- [ ] Power-cycle. Expect: our home screen

## What the result means

| Step 4 (UART on) | Step 5 (no UART) | Meaning |
|---|---|---|
| stock comes up | dark | The missing UART was the cause, and it's fixed |
| stock comes up | stock comes up | The UART isn't the cause. Started over USB, stock works either way, so the difference is in starting from the flash |
| dark | dark | At least one more thing is missing. Next suspect: the voltage and codec trims stock's boot0 does first (`boot0-handoff.md`) |
| dark | stock comes up | Unexpected: repeat both before believing it |

## 6. Optional: from the flash

Only if step 4 passed and step 5 stayed dark, and you have time to use the clip
again. This boot0's FEL window has never worked from the flash, so **getting back
needs the clip**.

- [ ] Fresh catch, then `tools/fel/boot0-write.sh tools/fel/boot0/boot0.img`.
      Expect: `flash now holds: v2`, then `verified`
- [ ] Power-cycle. Expect: our home screen
- [ ] Hold the status bar for 3 s. Expect: **the stock UI**
- [ ] Run `tools/fel/fel-catch.sh` and power-cycle. Note whether it catches
- [ ] Put v2 back: repeat step 1

## Leave it like this

The unit on v2 (step 1's state). Session B, the USB stick test
([bench queue](bench-queue.md), entry 5), starts from there.

## Notes

| | |
|---|---|
| Step 1: home screen / stock on hold | Both, and our home screen again after a power cycle. Only boot0 was written: the rest of the chip already matched. Full readback matches |
| Step 3: DRAM time, result | 64 MB in 5 ms, stock ready in 1090 ms, `result 0` |
| Step 4: stock UI? seconds to appear | **Yes.** Radio and Settings work. CarPlay not reported, time not noted. FEL left USB 4 s after the catch |
| Step 5: dark? | **Yes.** The FEL device stayed listed on USB but answered nothing, 30 s on |
| Step 6: from flash? FEL window caught? | not run |
