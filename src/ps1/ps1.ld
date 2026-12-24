ENTRY(_start)
SECTIONS {
  . = 0x80010000;
  .text : { KEEP(*(.text.start)) *(.text.hot*) *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { . = ALIGN(16); *(.data*) *(.sdata*) . = ALIGN(16); }
  __bss_start = .;
  .bss : { *(.sbss*) *(.bss*) *(COMMON) . = ALIGN(16); }
  _end = .;
  /DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.comment) *(.pdr) *(.note*) *(.gnu*) *(.eh_frame*) *(.mdebug*) }
}
