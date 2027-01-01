SECTIONS {
 . = 0x140001000;
 .text : { *(.text*) }
 . = ALIGN(0x1000);
 .data : { *(.data*) }
 . = ALIGN(0x1000);
 .reloc : { *(.reloc*) }
 /DISCARD/ : { *(.idata*) *(.note*) *(.eh_frame*) *(.rdata*) }
}
