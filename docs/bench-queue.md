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
