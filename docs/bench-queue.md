# Bench queue: tests waiting for hardware

Changes that build and pass every check we can run without the unit, waiting
for a session on the bench. Each entry says what changed, how to run it, and
what counts as a pass. When a test has run, its result goes into
[`devlog.md`](devlog.md) (what we saw, pass or fail) and the entry leaves this
list.

Anyone with a JOY-W022 (or a unit on the same F133 platform) is welcome to run
one and post the result in an issue. Read
[`boot-and-recovery.md`](boot-and-recovery.md) first and have a NOR backup.

**Building:** `make -C tools/fel/dram app2.s2` (needs `riscv64-elf-gcc`).
Binaries aren't committed; build from the commit named in the entry.

---

## 1. CarPlay audio behind our own screens

- **Branch / commit:** `carplay-net`, `0b412f9`
- **Status:** waiting for the bench (queued 2026-12-08)

**What changed.** While our screens were in front of CarPlay, its audio was
dropped, because playing it chopped
([devlog, 2026-11-28 afternoon](devlog.md)). The likely cause: every screen
starts with a full-screen gradient that was painted one screen row at a time.
The framebuffer is rotated, so each pixel of a row landed in a different cache
line, and a redraw could outlast the ~100 ms the audio ring keeps queued.

- `gfx_vgrad` now paints column by column, in the buffer's order.
  Pixel-identical to the old version in every test case on the host.
- CarPlay audio is no longer dropped while our screens are in front.
- The vblank wait tops up the audio ring (a weak `display_idle` hook).
- The CarPlay stats strip shows `gap Nms`: the longest time without an audio
  refill since CarPlay started.

**Steps.**
1. Catch the unit in FEL and write the image:
   `tools/fel/s2-write.sh dram/app2.s2` (from `tools/fel`). The script checks
   the image and the target area before writing, and verifies after.
2. Settings → **CarPlay stats: on**. Plug in the iPhone and play music.
3. Press **home**. Move between the home screen, Radio, Bluetooth and Settings
   for a minute, opening each page a few times. Listen.
4. Press **home** to go back to CarPlay and read the strip.

**Pass.**
- Music plays without chop on every page.
- `under` (output underruns) doesn't rise while you're on our screens.
- `gap` stays under ~100 ms.

**If it fails.** Note `gap`, `under` and `q` (the stream queue). A large
`gap` with the gradient fixed points next at how long `carplay_poll` (video
decode, USB) takes while our screens are up. A small `gap` but rising stream
underruns points at USB not being read often enough.

**Also check.** Home screen and page backgrounds look the same as before
(same gradient, no seams or stripes).

---

## 2. Who switches the speaker amp? (issue #3)

- **Branch:** none needed: measurement only, on stock and on our firmware
- **Status:** waiting for the bench (queued 2026-12-08)
- **Needs:** the case open, a multimeter, ideally a scope; the bench supply's
  current readout

**Why.** In our firmware the speaker amp stays powered with nothing playing
and gets warm. The stock app has no amp command
([`mcu-protocol.md`, amp section](mcu-protocol.md#amp-standby-and-mute-what-the-stock-app-does-static-2026-12-08)),
so the MCU (Bluetrum AB5301) or the hardware must switch it. This finds which
pin does it and who drives it.

**Steps.**
1. **Identify the amp.** Read the marking on the speaker amp chip (the big
   power part, usually on the heatsink). Photograph it. From its datasheet,
   note the **standby (STBY)** and **mute** pins and which level means on.
2. **Stock firmware** (boot stock: hold the status bar 3 s in ours, or let the
   selector fall back). Note the supply current, and STBY and mute pin
   voltages, in each state:
   - playing radio or Bluetooth at a normal volume;
   - muted (knob push);
   - volume at 0;
   - idle on the home screen with nothing playing for a minute;
   - **ACC off** (disconnect ACC, keep B+): wait until the screen goes off.
3. **Our firmware**, same states where they exist (playing radio, muted,
   idle on the home screen).
4. **Trace the pins.** With the unit off, check continuity from STBY and mute
   to the AB5301's pins (LQFP48) and to any nearby transistor. Note where
   each one goes.

**What counts as a result.** A table of the states with the current and the
two pin voltages, the amp's part number, and where STBY and mute lead.
- If they go to the AB5301 and change with ACC only, the MCU owns the amp: we
  look for the MCU command or state that drives them.
- If they go to the F133, we have a GPIO to drive.
- If they never change, the amp is always on by design, and the fix is just
  muting (which we already do).

---

## 3. The microphone: Siri and phone calls through CarPlay

- **Branch / commit:** `carplay-net` (see the commit "CarPlay: send the head unit's microphone to the phone")
- **Status:** waiting for the bench (queued 2026-12-08)

**What changed.** We already offered the phone a mono 48 kHz microphone in
`/info` but never sent anything. Now, when the phone sets up main audio
(stream 100) with a `dataPort`, which it does for calls and Siri, the firmware
starts the mic and streams it to that port until the stream is torn down.

- `mic.c`: MIC3 → ADC3 (the settings `micprobe.c` found on the bench),
  captured by DMA channel 1 into a 170 ms ring. Playback stays on channel 0.
- `carplay.c`: RTP packets like the downlink's, sealed with ChaCha20-Poly1305
  under `DataStream-Input-Encryption-Key`. Payload is big-endian 16-bit PCM,
  duplicated to stereo if the stream is stereo. The packet layout follows
  xcertplay's `MicrophonePacketizer`. A packet built by our code decrypts
  correctly with an independent ChaCha20-Poly1305 (Python `cryptography`) on
  the host.
- Packet size is the phone's `framesPerPacket` (20 ms if absent), halved until
  it fits one 1500-byte packet.
- The CarPlay stats strip shows `mic <packets>x<samples per packet> fpp
  <phone's framesPerPacket> pk <peak level>` while the mic runs.

**Steps.**
1. Build and write `app2.s2` as in entry 1 (it includes entry 1's change).
2. Settings → **CarPlay stats: on**. Plug in the iPhone.
3. **Siri:** press and hold the CarPlay home button (bottom-left of the
   CarPlay screen), or say "Hey Siri" to the phone. Ask something simple
   ("what time is it"). Watch the strip.
4. **A call:** call a second phone from the CarPlay Phone app. Talk from the
   driver's seat position; have the other side say what they hear.

**Pass.**
- The strip shows `mic` packets counting up while Siri listens or during the
  call, and `pk` rises when you talk.
- Siri understands the request.
- The other side of the call hears you clearly.
- Nothing else breaks: music plays before and after, and video and touch keep
  working.

**If it fails.** Note the strip, and the `S100`/`MIC`/`TD` tags in the request
log.
- No `MIC` tag: the phone didn't send a `dataPort` (or not at 48 kHz).
- `mic` counting but Siri hears nothing: check `pk`. A low peak means a gain
  problem. A normal peak means a packet problem (look at `fpp`).
- `drop` rising: the main loop isn't reading the mic often enough.

**Known gap.** There is no echo cancellation. In a call, the far side may
hear themselves through the speakers. Note how bad it is: that decides
whether AEC comes next.

---

## 4. Standby, and control over Bluetooth auto-connect

- **Branch / commit:** `carplay-net` (see the commit "Standby, and switches for Bluetooth and auto-connect")
- **Status:** waiting for the bench (queued 2026-12-08)

**Why.** The unit has no power button: it's on whenever it has power. And the
Bluetooth module (WB020) keeps its own pairing list and reconnects the last
phone by itself as soon as it powers up, whatever firmware runs. A phone near
the car (say, in the garage) gets grabbed.

**What changed.**
- **Standby:** a power icon at the right end of the status bar (on our own
  screens). Tap it: the backlight goes off (PWM duty 0), the key lights go off
  (`LED_OFF`), sound mutes, and Bluetooth disconnects and switches off. Any
  front-panel key or a touch wakes it where it was. The waking touch presses
  nothing. If an iPhone is plugged in during standby, CarPlay stays hidden
  until you wake the unit, then comes up.
- **Bluetooth page, two saved switches:**
  - **Bluetooth: on/off.** Off sends `AT#CD` (disconnect) then `AT#CB`. On
    sends `AT#CA` then `AT#CC`. This is the stock app's on/off pair. `CA` is
    only sent to undo our own `CB`, never at power-up.
  - **Auto-connect: on/off.** With it off, a connection that appears within
    30 s of power-up or a wake, without our asking, is the module's own
    reconnect, so we drop it (`AT#CD`). Choosing "CAR BT" on the phone later
    still connects. The Play button reads **Connect** when no phone is
    connected (and so does the knob push).
- Saved settings written by earlier builds still load. The new fields default
  to Bluetooth on, auto-connect on.

**Steps.**
1. **Standby.** Tap the power icon. Check the screen, key lights and sound
   are off and the supply current drops (note before/after). Press a key:
   it wakes to the same page. Repeat, waking with a touch.
2. **`CB` really is "off".** In standby, check the phone shows the car
   disconnected, and that choosing "CAR BT" on the phone **fails**. Also check
   the unit doesn't show up in the phone's Bluetooth device list as a new
   device. If the phone can still connect, `CB` isn't "off" (perhaps it's
   "leave pairing mode"): note what you see.
3. **`CA` brings it back.** Wake the unit. With auto-connect on, the phone
   reconnects within ~10 s.
4. **Auto-connect off.** Turn it off, power-cycle the unit (bench supply).
   The phone should connect briefly and then drop, or not at all. Then tap
   **Connect**: it connects and stays. Power-cycle again, wait 40 s, then pick
   "CAR BT" on the phone: it connects and stays.
5. **Bluetooth off.** Turn it off, power-cycle: the phone must not connect at
   all (not even briefly). Turn it on: it connects.
6. **Settings kept.** Your earlier volume, station and favorites are still
   there after flashing this build.

**Pass.** All six as described. The interesting failures:
- `CB`/`CA` do something else (step 2 or 3): then we try the stock app's
  other pair, `MG`/`MH` (a toggle in its Bluetooth settings), next session.
- The key lights stay on in standby: `LED_OFF` misbehaved on 2026-11-27;
  note what the lights do.

---

## 5. Does a stock unit take our files from a USB stick?

- **Branch / commit:** `carplay-net` (this entry; no firmware change)
- **Status:** **a stick install works on stock, 2026-12-30**, with an image from
  `tools/webflash/graft.py`. The `mkupdate.py` image below writes nothing.
  The uninstall stick works too (2026-12-31). See the [devlog](devlog.md).
- **Needs:** the SPI clip and Pico (`boot-and-recovery.md`), a FAT32 stick,
  the stock `stock/LTTF133.img`, about 45 minutes.

**Why.** Installing from a stick needs the stock updater to actually write.
On 2026-12-02 it accepted our image and started, but wrote nothing, even for
a vendor-exact control image ([devlog](devlog.md)). The bench unit had already
been converted to our firmware, and the updater worked when the unit was
stock. This test puts the bench unit back to exact stock and tries again. It
decides whether a stick install is possible at all, and whether a plain stock
update is a working uninstall.

**Build the test image** (only our two files; the boot0 item is the unit's
own, so the updater skips it):

```sh
make -C tools/fel/dram stage1.fw app2.s2
mkdir -p build/webflash && head -c 49152 stock/nor/after.bin > build/webflash/boot0-stock.bin
python3 tools/webflash/mkupdate.py --stage1 tools/fel/dram/stage1.fw \
    --stage2 tools/fel/dram/app2.s2 --boot0 build/webflash/boot0-stock.bin \
    -o build/webflash/ours/Update/LTTF133.img
python3 tools/webflash/sim_flash.py build/webflash/ours/Update/LTTF133.img stock/nor/after.bin
```

`sim_flash.py` should end with `SIMULATION PASSED` (checked 2026-12-08).

**Steps.** `$F` is the flashrom command from `boot-and-recovery.md` step 3.
From step 2 on the unit has no FEL window, so the clip is the only recovery.
Keep it handy.

1. **Save the converted state.** With 12 V off, clip on: `$F -r
   stock/nor/pre-stick-1.bin`, again to `pre-stick-2.bin`, `cmp` them.
2. **Back to exact stock.** `$F -w stock/nor/after.bin` (whole chip, ends
   `VERIFIED.`). Clip off, 12 V on: the stock UI comes up, no "NOR" anywhere.
3. **Control: a plain stock update.** Stick with `Update/LTTF133.img` = the
   unmodified `stock/LTTF133.img`. Insert with the unit running. Note the
   progress and how long it takes (it took ~30–45 s before the conversion,
   ~4–5 s while converted).
4. **Our image.** Stick with `build/webflash/ours/Update/LTTF133.img`. Same
   notes. The unit should reboot into normal stock: our files do nothing
   without the picker. Then 12 V off, clip on, `$F -r stock/nor/after-ours.bin`
   and check:
   ```sh
   python3 - <<'PY'
   d = open("stock/nor/after-ours.bin", "rb").read()
   s1 = open("tools/fel/dram/stage1.fw", "rb").read()
   s2 = open("tools/fel/dram/app2.s2", "rb").read()
   print("stage1", d[0x120000:0x120000 + len(s1)] == s1)
   print("stage2", d[0xD20000:0xD20000 + len(s2)] == s2)
   a = open("stock/nor/after.bin", "rb").read()
   print("rest of 0..0xF20000 unchanged",
         d[:0x120000] == a[:0x120000] and d[0x130000:0xD20000] == a[0x130000:0xD20000])
   PY
   ```
5. **Uninstall by stock update.** Repeat step 3, then read the chip again
   (`after-uninstall.bin`). Expected: `0xD20000` onwards is zeros again (the
   stock data item runs to `0xF20000`). The 4 KB of stage one at `0x120000`
   stays (stock never writes there; stock's boot0 never reads it).
6. **Put the bench unit back.** `$F -w stock/nor/pre-stick-1.bin`, clip off,
   power on: FEL window, then ours, as before this test.

**Then the real install stick (added 2026-12-30).** Only if steps 3 to 5 passed,
before step 6. Step 4's image leaves boot0 alone; this one replaces it with the
patched stock boot0, whose fallbacks are proven.

```sh
python3 tools/webflash/mkinstall.py stock/LTTF133.img     # -> build/install/
```

- Install stick on exact stock. Expect a restart into **our** home screen. Pull
  the stick, or leave it in to run entry 7's backup.
- `fel-catch.sh` and a power cycle: the FEL window catches.
- Hold the status bar 3 s: stock starts. Then the uninstall stick: stock on every
  boot, and a clip read has stock's boot0 (`after.bin`'s first 48 KB) again.
- The stick carries a newer stage two (Dec 8 code, Dec 30 build) than the unit has
  run. If our screen doesn't come up, the watchdog should fall back to stock: that
  is a stage-two problem, not an install failure.

**Pass.** Steps 3 and 4 take tens of seconds, step 4's check prints three
`True`, and step 5 shows the stage-two area cleared. Then the stick install
and the uninstall both work on a stock unit, and the blocker was our
conversion. **If step 3 or 4 writes nothing on exact stock,** the blocker is
elsewhere (the next instrument is the serial console). Note the screen text
and timing either way.

---

## 6. Our own boot0, over FEL (nothing written to the flash)

- **Branch / commit:** `standalone-install-tests` (PR link on GitHub)
- **Status:** **DONE — our own boot0 cold-boots our firmware from NOR** (2026-12-09).
  The DRAM auto-scan blocker is solved. Root cause: the U-Boot C driver
  (`dram_sun20i_d1.c`) is a *mistranslation* of the vendor HAL — its
  `auto_scan_dram_config` failed (`DX0=3/DX1=0`, 0 MB) on FEL **and** on a real
  NOR power-on (option **(a)** tested FALSE via clip: the scan does not pass
  outside FEL). The fix is option **(c)**: link the vendor's own `mctl_hal.S`
  — the exact code stock boot0 runs on this board — instead of the C driver
  (glue in `third_party/dram/dram_hal.c`; the `.S`/`.o` are built from a local
  xfel checkout with the Xuantie toolchain and are gitignored). Under FEL the
  HAL brings DRAM up (`single rank and full DQ`, **64 MB**, simple write test
  OK); flashed to NOR, the unit cold-boots straight to our UI. The parameter
  blob is byte-identical to stock boot0's `dram_para` at `0x38`. Full detail:
  `docs/devlog.md` 2026-12-09 + `docs/standalone-install-tests.md`.
- **Needs:** nothing — done. (History: the blocker was scoped as options
  (a)/(b)/(c) on 2026-12-08; (a) was disproven, (c) landed.)
- **Follow-up (2026-12-09 evening) — the stock-fallback path.** The *ours* half is
  done; the hold-bar "boot stock once" half is not. First hardware run of
  `load_stock` found + fixed a package-header bound bug (directory capped at 512 B;
  a 2-item package needs 800 → bound it by package `size`), and added a safe
  fallback (stock fail → boot ours, never dark). The record chain (melis unpack, K,
  gate, derive) is **proven correct offline** with boot0's own `LzmaDec` (2,240,328
  bytes, K=0xe9, record `005241579de90000` == `record.h`), and the runtime SID read
  is **ruled out** (hardcoded bench SID → still dark). What's left: the NOR-run
  stock boot hangs — `load_stock` succeeds, jumps to Melis, Melis dies dark. It's
  unobservable as-is (SRAM log unreachable: unit hangs post-jump; the FEL window
  won't enumerate). **Next:** add NOR-breadcrumb logging to boot0's stock path
  (SID/record/progress → a scratch sector, clip-read after the hang). Detail:
  `docs/devlog.md` 2026-12-09 (evening).
- **Update (2026-12-30): cause found and fixed, confirmed over FEL.** Our
  boot0 left every UART off, and Melis waits forever on one it expects to be on
  ([`boot0-handoff.md`](boot0-handoff.md#the-console-uart)). Record:
  [`session-a.md`](session-a.md). Left: the same from the flash (its step 6).

**What changed.** [`tools/fel/boot0`](../tools/fel/boot0/README.md) is our own
boot0, the piece a stick install needs (entry 5). It sets up clocks and DRAM
itself, then picks ours or stock, and for stock does what stock boot0 does
([`boot0-handoff.md`](boot0-handoff.md)). Here it runs from SRAM under FEL, so
each step is tried without touching the flash. Run each step from a **fresh
catch without `xfel ddr`**: `tools/fel/fel-catch.sh`, then power-cycle.

**Build.**

```sh
make -C tools/fel/boot0 record STOCK=stock/nor/after.bin
make -C tools/fel/boot0
tools/fel/boot0/test/run_host.sh stock/nor/after.bin   # the two lines must match
```

**Steps.**
1. **`tools/fel/boot0-try.sh test`.** Expect a log ending like:
   ```
   DRAM 64 MB, ... ms
   stock: package 110000 bytes, 2 items, ... ms
   stock: item 0 'melis-lzma' at 400, fef76 bytes
   stock: unpacked 2240328 bytes in ... ms (res 0, status 1)
   stock: item 1 'melis-config' at ff400, e800 bytes
   stock: header record written
   test: result 0
   ```
   Note the times. If it hangs, power-cycle (nothing was written) and run
   `boot0-try.sh log` after the next catch only if the unit wasn't
   power-cycled (the log is in SRAM). If DRAM fails, the log says so.
2. **`boot0-try.sh stock`** (fresh catch). The stock UI comes up. Check the
   radio plays, Settings opens, and CarPlay starts with the iPhone. **This is
   the step that matters:** stock started by our code. Note the time from the
   command to the stock UI, and anything odd.
3. **`boot0-try.sh ours`** (fresh catch). Our firmware comes up from the flash
   (stage one, then stage two) and runs normally for a minute (the watchdog is
   armed, so a hang would reset the unit).
4. **`boot0-try.sh pick`** (fresh catch): ours. Then catch again and set the
   firmware's "stock once" flag first:
   `~/src/xfel/xfel write32 0x07090114 0x57C0B007`, then `boot0-try.sh pick`:
   stock.

**Pass.** All four. Then the next entry writes `boot0.img` to the flash (the
FEL window and the power-up path can only be tested there), with
`boot0-write.sh` taught to accept it.

**Interesting failures.**
- Step 1 hangs in DRAM init: the U-Boot driver and stock's settings disagree
  somewhere. The log shows how far it got.
- Step 2 shows "hardware error" or stops at the splash: the handoff misses
  something stock boot0 sets (clocks are the first suspect; see the unknowns
  in `boot0-handoff.md`).

## 7. Back up the flash to a USB stick, from our firmware

- **Branch / commit:** `boot-picker` (see the PR)
- **Status:** waiting for the bench (queued 2026-12-08)
- **Needs:** the bench unit with stage two written the usual way
  (`tools/fel/s2-write.sh`), a FAT32 USB stick with 17 MB free (the install
  stick is the real case: it still holds `Update/LTTF133.img`), the clip for a
  before/after read if wanted. The unit's flash isn't written except the
  settings sector, which is written on every boot anyway.

**What changed.** After a stick install the user's stick is still in the
USB-A port at the first boot. Our firmware now copies the whole 16 MB flash
onto it as `FLASH00.BIN` (then `FLASH01.BIN`, ...) before anything else uses
the port. New code: `usbms.c` (USB host mass storage: Bulk-Only, SCSI
READ/WRITE(10)), `fat32w.c` (adds one new file, contiguous, read back and
CRC-checked before the folder entry is written: existing files are never
touched), `backup.c` (the screen). It runs by itself on the first three boots
that find no backup (counted before each try, so a crash can't repeat
forever, and before `fw_boot_ok()`, so a hang lets the next boot go to stock),
and any time from **Settings → Back up to USB**.

What's in the copy: everything, as it stands after the install, so our boot0
at 0x0 rather than stock's; the rest is the unit's own (the 0xC000 data area,
UDISK with stock's settings). With the user's `LTTF133.img` that's a full
restore of this unit.

**Tested on the Mac.** `tools/fel/dram/test/fat32w_check.sh`: images from
`newfs_msdos`, superfloppy and MBR-partitioned, 512 B to 32 KB clusters, files
already present; the file reads back identical through mtools and
`fsck_msdos` finds nothing. FAT16, a full stick and a blank one are refused
with the image unchanged. The USB side has never run.

**Steps.**
1. `make -C tools/fel/dram app2.s2`, `tools/fel/s2-write.sh`. Power-cycle
   **with the stick in the USB-A port**. Expect "Backing up the flash to the
   USB stick", a bar that fills twice (copy, then check), then "Flash backed
   up: Saved FLASH00.BIN", with a CRC-32 and the time. Note the time.
2. On the Mac: `crc32 FLASH00.BIN` matches the screen, and
   `cmp FLASH00.BIN <a clip read taken now>` is identical (if the clip is at
   hand; otherwise compare 0x10000.. against `stock/nor/after.bin`, which
   should match except stage one, stage two and settings).
   `fsck_msdos -n` on the stick is clean; `Update/LTTF133.img` is unchanged.
3. Power-cycle again with the stick in: no backup this time (done).
   Settings → Back up to USB: `FLASH01.BIN`.
4. Settings → Back up to USB with no stick: "no USB stick" after 10 s; then
   with the iPhone connected: "Unplug the iPhone first". CarPlay still starts
   after each.

**Pass.** Steps 1–4, and CarPlay works afterwards without a power cycle.

**Interesting failures.**
- "no device descriptor": `usbms.c` writes the endpoint-0 speed register at
  0x8C (Linux's sunxi layout); `carplay.c` writes 0x8A, which works for the
  iPhone. If enumeration fails here but works for CarPlay, try 0x8A.
- "write failed" after a while: a stick that's slow to program (each packet
  may NAK for 5 s). The log line has the SCSI result.
- It hangs: the watchdog resets into stock (not ours) once; the next boot
  tries again, three times at most.
