OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)
PHDRS {
  text PT_LOAD FLAGS(5);
  ro PT_LOAD FLAGS(4);
  data PT_LOAD FLAGS(6);
  stack PT_GNU_STACK FLAGS(6);
  sdk_text PT_LOAD FLAGS(5);
  sdk_ro PT_LOAD FLAGS(4);
  sdk_data PT_LOAD FLAGS(6);
}
SECTIONS {
  . = 0x0000100000000000;
  /* Keep legacy fixture addresses fixed; library constants get distinct R/NX pages. */
  .text : { *user-probe-app.o(.text*) } :text
  ASSERT(SIZEOF(.text) <= 4096, "legacy fixture text exceeds one page")
  .rodata : ALIGN(4096) { *user-probe-app.o(.rodata* .lrodata*) } :ro
  ASSERT(SIZEOF(.rodata) <= 4096, "legacy fixture rodata exceeds one page")
  .data : ALIGN(4096) { *user-probe-app.o(.data* .ldata*) } :data
  ASSERT(ADDR(.data) == 0x0000100000002000, "legacy fixture data address changed")
  .bss : { *user-probe-app.o(.bss* .lbss*) } :data
  .sdk_text : ALIGN(4096) { *(.text* .ltext*) } :sdk_text
  .sdk_rodata : ALIGN(4096) { *(.rodata* .lrodata*) } :sdk_ro
  ASSERT(SIZEOF(.sdk_rodata) > 0, "missing upstream SDK constants")
  .sdk_data : ALIGN(4096) { *(.data* .ldata*) } :sdk_data
  .sdk_bss : { *(.bss* .lbss* COMMON) } :sdk_data
  ASSERT(SIZEOF(.sdk_data) + SIZEOF(.sdk_bss) > 0, "missing upstream writable storage")
  /DISCARD/ : { *(.note*) *(.comment*) *(.eh_frame*) }
}
