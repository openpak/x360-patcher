/* Fixed base from the Makefile (DLL_BASE via --defsym); relocs are stripped.
 * tools/x360_layout.py rejects bases a title or firmware module can reuse. */
OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc:common)
ENTRY(openpak_entry)
SECTIONS
{
    . = OPENPAK_DLL_BASE + 0x1000;
    .rdata : { *(.rodata .rodata.* .sdata2 .sdata2.*) }
    . = ALIGN(0x10000);
    .text : { *(.text.xsdk_thunk_*) *(.text .text.*) }
    . = ALIGN(0x10000);
    .data : { KEEP(*(.worker_status)) *(.data .data.* .sdata .sdata.*) }
    .bss : { *(.sbss .sbss.* .bss .bss.* COMMON) }
    .xsdk.imports 0 : { KEEP(*(.xsdk.imports)) }
    /DISCARD/ : { *(.comment .note.* .gnu.attributes .eh_frame*) }
}
