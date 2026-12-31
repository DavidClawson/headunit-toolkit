# Install the open firmware from a USB stick

Put our firmware on a stock unit, and take it off again, with a USB stick. No case
opening and no clip, **as long as nothing goes wrong**.

> **Experimental. Read this first.**
> - It has been done on **one unit**: a SJoyBring double-DIN, model **JOY-W022**
>   (2026-12-30/31: two installs and one uninstall, every one worked).
> - The update rewrites the bootloader. **If power is lost while it runs, the unit may
>   not start**, and the fix is opening the case and using an SPI clip
>   ([`boot-and-recovery.md`](boot-and-recovery.md)).
> - Do it on a bench unit with a steady supply, not on the stereo in your car.
> - **Built in but not yet tested on a unit:** CarPlay sound behind our own screens, the
>   microphone (Siri, calls), standby, Bluetooth auto-connect control, and the flash
>   backup to a stick ([`bench-queue.md`](bench-queue.md)).
> - This is a developer firmware, not a finished replacement for stock. Stock stays
>   on the unit, one long press away.

## You need

- A unit running stock firmware, and **its own `LTTF133.img`** from the manufacturer or
  seller. It's what the install is built from, and it's your uninstaller. No file, no
  install: we can't share one.
- A FAT32 USB stick with 20 MB free
- A Linux PC or a Mac with Python 3.10+, `make` and a bare-metal RISC-V GCC. Tested on
  Linux with T-Head's Xuantie toolchain unpacked in `~/toolchains/xuantie/`;
  `riscv64-elf-` and `riscv64-unknown-elf-` compilers are also picked up.

## 1. Build the sticks

```sh
pip install -e .
python3 tools/webflash/mkinstall.py path/to/LTTF133.img
```

It checks your file, builds everything on your computer, simulates the update, and
writes `build/install/install/` and `build/install/uninstall/`. **If it refuses your
file, stop.** The patch fits one exact stock bootloader; please open an issue with the
message and your model instead of working around it.

Both folders contain the manufacturer's code. They're for your unit: don't share them.

## 2. Install

1. Copy the `Update` folder from `build/install/install/` to the top of the stick, and
   eject it properly.
2. Start the unit and let stock settle. Plug the stick into the USB port.
3. **Don't touch the power.** It takes 45 to 60 seconds. *If it takes about 5, nothing
   was written.*
4. Pull the stick out when the unit restarts. Our home screen comes up. (With a stick
   left in, the firmware backs up the flash to it. That hasn't been tested yet.)

## 3. Going back

| | |
|---|---|
| Use stock once | hold the status bar for 3 seconds |
| Uninstall | start stock that way, then plug in a stick with the `Update` folder from `build/install/uninstall/`. 45 to 60 seconds, same rules. Then power-cycle: stock starts directly |

## If something goes wrong

- **Our firmware doesn't start:** wait. A watchdog restarts the unit into stock.
- **Stock doesn't start either:** each power-up opens a 3-second USB recovery window. See
  `fel-catch.sh` in [`tools/fel`](../tools/fel/README.md). It needs a USB cable with
  the 5 V wire cut.
- **Nothing at all:** the clip, and [`boot-and-recovery.md`](boot-and-recovery.md).

## Tell us how it went

Working or not, please [open an issue](https://github.com/DavidClawson/headunit-toolkit/issues)
with the model, the version text from Settings, how long the update took, and what the
screen did.
