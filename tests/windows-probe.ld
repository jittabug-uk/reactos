/* Fixed preferred base in the existing isolated Ninja user range.
 * No relocation, import, or TLS tables in this first test executable. */
SECTIONS
{
 . = 0x100000001000;
 .text : { *(.text*) }
 . = ALIGN(0x1000);
 .rdata : { *(.rdata*) }
 . = ALIGN(0x1000);
 .data : { *(.data*) }
 . = ALIGN(0x1000);
 .bss : { *(.bss*) }
 /DISCARD/ : { *(.idata*) *(.reloc*) *(.note*) *(.eh_frame*) }
}
