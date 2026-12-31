# DRAM programs for FEL (load/run with tools/fel/felrun.py). Needs riscv64-elf-gcc.
CROSS ?= riscv64-elf-
CFLAGS = -march=rv64gc_zicsr -mabi=lp64d -mcmodel=medany -O2 -ffreestanding \
         -fno-builtin -nostdlib -nostartfiles -Wall -Wextra -fno-tree-loop-distribute-patterns
LDFLAGS = -T dram.ld -Wl,--build-id=none -Wl,--no-warn-rwx-segments
PROGS = stage1 memtest clock dsi1 dsi2 dsion dsi3 dsi4 ui touch touchrate vsync app hang radio twiscan bdtest bbscan bttest calltest pbtest spitest bltest ledtest audtest dmatest mixtest adctest usbtest ncmtest iphonetest carplaytest micprobe

all: $(PROGS:=.bin)

.PRECIOUS: %.elf
COMMON = start.S lib.c dsi.c display.c gfx.c font8x16.c font16x32.c home.c twi.c gt911.c uart.c mcu.c input.c fw.c bbi2c.c tuner.c radio_ui.c bt.c bt_ui.c call_ui.c spinor.c settings.c settings_ui.c audio.c musb.c usbms.c fat32w.c backup.c
# CarPlay receiver pieces: pairing (SRP-6a, Ed25519, X25519, ChaCha20-Poly1305 via Monocypher)
CRYPTO = bn.c srp.c pair.c hashes.c bplist.c h264dec.c h264.c ve.c video.c third_party/monocypher/monocypher.c third_party/monocypher/monocypher-ed25519.c
CARPLAY = carplay.c mic.c $(CRYPTO)
CARPLAY_H = carplay.h mic.h bn.h srp.h pair.h hashes.h bplist.h h264dec.h h264.h ve.h video.h lib.h display.h gfx.h musb.h twi.h audio.h gt911.h

%.elf: %.c $(COMMON) lib.h dsi.h display.h gfx.h home.h twi.h gt911.h uart.h mcu.h input.h fw.h tuner.h radio_ui.h bt.h bt_ui.h call_ui.h spinor.h settings.h settings_ui.h audio.h musb.h usbms.h fat32w.h backup.h sine256.h bbi2c.h ../bootsel/fwboot.h panel_init.h dram.ld
	$(CROSS)gcc $(CFLAGS) -ffunction-sections -fdata-sections $(LDFLAGS) -Wl,--gc-sections -o $@ $(COMMON) $<

%.bin: %.elf
	$(CROSS)objcopy -O binary $< $@
	@echo "$@: $$(wc -c < $@) bytes at $$($(CROSS)nm $< | sed -n 's/^0*\([0-9a-f]*\) T _start$$/0x\1/p')"

clean:
	rm -f *.elf *.bin *.s2
.PHONY: all clean

# stage two: the full firmware linked at 0x40100000, for NOR S2_ADDR (see ../bootsel/fwboot.h)
app2.elf: app.c $(COMMON) $(CARPLAY) $(CARPLAY_H) stage2.ld
	$(CROSS)gcc $(CFLAGS) -ffunction-sections -fdata-sections -T stage2.ld -Wl,--build-id=none -Wl,--no-warn-rwx-segments -Wl,--gc-sections -o $@ $(COMMON) $(CARPLAY) app.c
# the app under FEL (APP_SECONDS: how long it runs before returning to FEL)
APP_SECONDS ?= 60
app.elf: app.c $(COMMON) $(CARPLAY) $(CARPLAY_H) dram.ld
	$(CROSS)gcc $(CFLAGS) -DSECONDS=$(APP_SECONDS) -ffunction-sections -fdata-sections $(LDFLAGS) -Wl,--gc-sections -o $@ $(COMMON) $(CARPLAY) app.c
app2.s2: app2.bin
	./mkfw.py --stage2 $< -o $@
stage1.fw: stage1.bin
	./mkfw.py $< -o $@

carplaytest.elf: carplaytest.c $(COMMON) $(CARPLAY) $(CARPLAY_H) dram.ld
	$(CROSS)gcc $(CFLAGS) -ffunction-sections -fdata-sections $(LDFLAGS) -Wl,--gc-sections -o $@ $(COMMON) $(CARPLAY) $<

# the role-switch transition tested against the Mac (no iPhone)
carplaymac.elf: carplaytest.c $(COMMON) $(CARPLAY) $(CARPLAY_H) dram.ld
	$(CROSS)gcc $(CFLAGS) -DMACTEST -ffunction-sections -fdata-sections $(LDFLAGS) -Wl,--gc-sections -o $@ $(COMMON) $(CARPLAY) $<

# video engine: H.264 decode test (vdec_vectors.h is generated: python3 test/mk_vdec_vectors.py, needs ffmpeg)
vdec_vectors.h: test/mk_vdec_vectors.py
	python3 test/mk_vdec_vectors.py
h264test.elf: h264test.c h264.c ve.c h264.h ve.h vdec_vectors.h $(COMMON) lib.h display.h gfx.h dram.ld
	$(CROSS)gcc $(CFLAGS) -ffunction-sections -fdata-sections $(LDFLAGS) -Wl,--gc-sections -o $@ $(COMMON) h264.c ve.c $<
h264seqtest.elf: h264seqtest.c h264dec.c h264.c ve.c h264dec.h h264.h ve.h vdec_vectors.h $(COMMON) lib.h display.h gfx.h dram.ld
	$(CROSS)gcc $(CFLAGS) -ffunction-sections -fdata-sections $(LDFLAGS) -Wl,--gc-sections -o $@ $(COMMON) h264dec.c h264.c ve.c $<
videotest.elf: videotest.c video.c video.h h264dec.c h264.c ve.c h264dec.h h264.h ve.h vdec_vectors.h $(COMMON) lib.h display.h gfx.h dram.ld
	$(CROSS)gcc $(CFLAGS) -ffunction-sections -fdata-sections $(LDFLAGS) -Wl,--gc-sections -o $@ $(COMMON) video.c h264dec.c h264.c ve.c $<
