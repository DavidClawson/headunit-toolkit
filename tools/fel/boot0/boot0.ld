/* Our boot0 in SRAM: the boot ROM loads it at 0x20000. Everything, .bss and
   the log included, stays below 0x28000: under FEL that's the area xfel's own
   payloads use, so a test run can't disturb the boot ROM's FEL state. */
ENTRY(_start)
MEMORY {
	sram (rwx) : org = 0x00020000, len = 0x00007000
	log  (rw)  : org = 0x00027000, len = 0x00001000
}
SECTIONS
{
	.text : { KEEP(*(.text.start)) *(.text*) } > sram
	.rodata : { *(.rodata*) *(.srodata*) } > sram
	.data : { *(.data*) *(.sdata*) __global_pointer$ = . + 0x800; } > sram
	__image_end = .;
	.bss (NOLOAD) : { __bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(8); __bss_end = .; } > sram
	__log = ORIGIN(log);
	__log_size = LENGTH(log);
	/DISCARD/ : { *(.comment) *(.riscv.attributes) *(.note*) *(.eh_frame*) }
}
