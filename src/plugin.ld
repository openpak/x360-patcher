/* Fixed system-space bring-up address; not relocatable. Must match --image-base.
 * Availability under the target DashLaunch installation requires hardware proof. */
OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc:common)
ENTRY(openpak_entry)
SECTIONS
{
    . = 0x91000000 + 0x1000;
    .rdata : { *(.rodata .rodata.* .sdata2 .sdata2.*) }
    . = ALIGN(0x10000);
    .text : { *(.text.xsdk_thunk_*) *(.text .text.*) }
    . = ALIGN(0x10000);
    .data : { *(.data .data.* .sdata .sdata.*) }
    .bss : { *(.sbss .sbss.* .bss .bss.* COMMON) }
    .xsdk.imports 0 : { KEEP(*(.xsdk.imports)) }
    /DISCARD/ : { *(.comment .note.* .gnu.attributes .eh_frame*) }
}
