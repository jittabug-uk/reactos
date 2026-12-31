OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)
PHDRS {
  text PT_LOAD FLAGS(5);
  ro PT_LOAD FLAGS(4);
  data PT_LOAD FLAGS(6);
  stack PT_GNU_STACK FLAGS(6);
}
SECTIONS {
  . = 0x0000100000000000;
  .text : { *(.text*) } :text
  .rodata : ALIGN(4096) { *(.rodata*) } :ro
  .data : ALIGN(4096) { *(.data*) } :data
  .bss : { *(.bss*) } :data
  /DISCARD/ : { *(.note*) *(.comment*) *(.eh_frame*) }
}
