# Our own boot0 (README.md). Needs riscv64-elf-gcc. The header record is derived
# at runtime from the chip's SID fuse + a buffer in the unpacked firmware, so no
# vendor bytes are baked in and record.h is no longer required. (`make record`
# still works — only for cross-checking the derivation against your unit's stock
# boot0 during development.)
CROSS ?= riscv64-elf-
CFLAGS = -march=rv64gc_zicsr -mabi=lp64d -mcmodel=medany -Os -ffreestanding \
         -fno-builtin -nostdlib -nostartfiles -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -fno-tree-loop-distribute-patterns \
         -ffunction-sections -fdata-sections -I. -Icompat -Ithird_party/lzma \
         -DZ7_ST -D_LZMA_SIZE_OPT
SRC = start.S main.c clock.c ../dram/lib.c ../dram/spinor.c \
      third_party/dram/dram_sun20i_d1.c third_party/lzma/LzmaDec.c
HDR = boot0.h uboot_shim.h record.h ../dram/lib.h ../dram/spinor.h ../bootsel/fwboot.h \
      third_party/dram/dram_sun20i_d1.h third_party/lzma/LzmaDec.h boot0.ld

all: boot0.img

record.h:
	@echo "record.h missing: make record STOCK=<your stock NOR backup or LTTF133.img>" >&2; exit 1
record:
	./mkrecord.py $(STOCK)

boot0.elf: $(SRC) $(HDR)
	$(CROSS)gcc $(CFLAGS) -T boot0.ld -Wl,--build-id=none -Wl,--no-warn-rwx-segments -Wl,--gc-sections -o $@ $(SRC)
boot0.bin: boot0.elf
	$(CROSS)objcopy -O binary -R .bss $< $@
	@$(CROSS)size $<
boot0.img: boot0.bin mkimage.py
	./mkimage.py $< $@

clean:
	rm -f boot0.elf boot0.bin boot0.img
.PHONY: all clean record
