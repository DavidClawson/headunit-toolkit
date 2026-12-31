# cross.mk: pick the RISC-V toolchain prefix. Set CROSS yourself to override.
# riscv64-elf- (Homebrew), else riscv64-unknown-elf- on PATH, else a Xuantie
# toolchain unpacked under ~/toolchains/xuantie (T-Head's gcc; it also
# assembles boot0's DRAM HAL).
ifeq ($(origin CROSS),undefined)
CROSS := $(shell \
  if command -v riscv64-elf-gcc >/dev/null 2>&1; then echo riscv64-elf-; \
  elif command -v riscv64-unknown-elf-gcc >/dev/null 2>&1; then echo riscv64-unknown-elf-; \
  else g=$$(ls -d $$HOME/toolchains/xuantie/*/bin/riscv64-unknown-elf-gcc 2>/dev/null | tail -1); \
    if [ -n "$$g" ]; then echo "$${g%gcc}"; else echo riscv64-elf-; fi; fi)
endif
# newer linkers relax our out-of-section symbols against gp and then overflow
NO_RELAX_GP := $(shell $(CROSS)ld --help 2>/dev/null | grep -q -- --no-relax-gp && echo -Wl,--no-relax-gp)

.DEFAULT_GOAL :=
print-cross:
	@echo $(CROSS)
.PHONY: print-cross
.DEFAULT_GOAL :=
