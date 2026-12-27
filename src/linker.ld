OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)
PHDRS { text PT_LOAD FLAGS(5); ro PT_LOAD FLAGS(4); data PT_LOAD FLAGS(6); }
SECTIONS {
  . = 1M;
  __kernel_start = .;
  .multiboot2 : ALIGN(8) { KEEP(*(.multiboot2)) } :text
  .text : ALIGN(4096) { *(.text.boot) *(.text*) } :text
  .rodata : ALIGN(4096) { *(.rodata*) } :ro
  .data : ALIGN(4096) { *(.data*) } :data
  .bss : ALIGN(4096) { *(COMMON) *(.bss*) } :data
  __kernel_end = .;
  /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.note*) }
  ASSERT(. < 0x40000000, "Early kernel must fit below 1 GiB")
}
