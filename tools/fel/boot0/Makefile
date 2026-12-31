# Our own boot0 (README.md). Needs riscv64-elf-gcc. The header record is derived
# at runtime from the chip's SID fuse + a buffer in the unpacked firmware, so
# record.h is no longer required. The image is NOT free of vendor code, though: it
# links the vendor DRAM HAL (below), so don't publish boot0.bin/.img. (`make record`
# still works — only for cross-checking the derivation against your unit's stock
# boot0 during development.)
include ../cross.mk
CFLAGS = -march=rv64gc_zicsr -mabi=lp64d -mcmodel=medany -Os -ffreestanding \
         -fno-builtin -nostdlib -nostartfiles -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -fno-tree-loop-distribute-patterns \
         -ffunction-sections -fdata-sections -I. -Icompat -Ithird_party/lzma \
         -DZ7_ST -D_LZMA_SIZE_OPT
# Vendor DRAM HAL (see third_party/dram/dram_hal.c for why): the exact code the
# stock boot0 runs on this board, assembled from xfel's mctl_hal.S. It uses
# T-Head C906 custom instructions (lrbu/extu/swia/ldd/...), so it must be
# assembled with the Xuantie toolchain — the stock riscv64-elf-gcc cannot.
# Neither the .S nor the .o is in git (vendor-derived bytes). To (re)build the
# object from source:  make third_party/dram/mctl_hal.o XUANTIE_CC=<gcc path>
# (when CROSS is the Xuantie toolchain itself, XUANTIE_CC defaults to it).
XFEL_DIR  ?= $(HOME)/src/xfel
XUANTIE_CC ?= $(if $(findstring uantie,$(CROSS)),$(CROSS)gcc)
HAL_DIR   = third_party/dram
HAL_S     = $(HAL_DIR)/mctl_hal.S
HAL_O     = $(HAL_DIR)/mctl_hal.o
HAL_MARCH = rv64gc_xtheadba_xtheadbb_xtheadmemidx_xtheadmempair
SRC = start.S main.c clock.c ../dram/lib.c ../dram/spinor.c \
      third_party/dram/dram_hal.c $(HAL_O) third_party/lzma/LzmaDec.c
HDR = boot0.h uboot_shim.h ../dram/lib.h ../dram/spinor.h ../bootsel/fwboot.h \
      third_party/lzma/LzmaDec.h boot0.ld

.DEFAULT_GOAL := all
$(HAL_S):
	@test -f $(XFEL_DIR)/payloads/d1_f133/f133-ddr/source/mctl_hal.S || { \
	  echo "mctl_hal.S missing: set XFEL_DIR to a xfel checkout (default ~/src/xfel)"; exit 1; }
	cp $(XFEL_DIR)/payloads/d1_f133/f133-ddr/source/mctl_hal.S $@
	@echo "copied $(HAL_S) from $(XFEL_DIR)"

$(HAL_O): $(HAL_S)
	@test -n "$(XUANTIE_CC)" && test -x "$(XUANTIE_CC)" || { \
	  echo "mctl_hal.o needs the Xuantie (T-Head) toolchain to assemble:"; \
	  echo "  make $(HAL_O) XUANTIE_CC=/path/to/riscv64-unknown-elf-gcc"; \
	  echo "(stock riscv64-elf-gcc lacks the C906 custom instructions)"; exit 1; }
	$(XUANTIE_CC) -march=$(HAL_MARCH) -mabi=lp64d -mcmodel=medany -c $< -o $@
	@echo "built $(HAL_O) with $(XUANTIE_CC)"

all: boot0.img

record:
	./mkrecord.py $(STOCK)

boot0.elf: $(SRC) $(HDR)
	$(CROSS)gcc $(CFLAGS) -T boot0.ld -Wl,--build-id=none -Wl,--no-warn-rwx-segments -Wl,--gc-sections $(NO_RELAX_GP) -o $@ $(SRC)
boot0.bin: boot0.elf
	$(CROSS)objcopy -O binary -R .bss $< $@
	@$(CROSS)size $<
boot0.img: boot0.bin mkimage.py
	./mkimage.py $< $@

clean:
	rm -f boot0.elf boot0.bin boot0.img
.PHONY: all clean record
