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
