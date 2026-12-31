OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)
PHDRS {
  text PT_LOAD FLAGS(5);
  ro PT_LOAD FLAGS(4);
  data PT_LOAD FLAGS(6);
  stack PT_GNU_STACK FLAGS(6);
  sdk_text PT_LOAD FLAGS(5);
}
SECTIONS {
  . = 0x0000100000000000;
  /* Keep the legacy assembly fixture addresses stable as SDK text grows. */
  .text : { *user-probe-app.o(.text*) } :text
  ASSERT(SIZEOF(.text) <= 4096, "legacy fixture text exceeds one page")
  .rodata : ALIGN(4096) { *(.rodata* .lrodata*) } :ro
  ASSERT(SIZEOF(.rodata) <= 4096, "legacy fixture rodata exceeds one page")
  .data : ALIGN(4096) { *(.data* .ldata*) } :data
  ASSERT(ADDR(.data) == 0x0000100000002000, "legacy fixture data address changed")
  .bss : { *(.bss* .lbss*) } :data
  .sdk_text : ALIGN(4096) { *(.text* .ltext*) } :sdk_text
  /DISCARD/ : { *(.note*) *(.comment*) *(.eh_frame*) }
}
