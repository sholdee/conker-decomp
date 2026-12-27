/* port/oracle: the link of the trace code (oracle.c, hooks.c) at a fixed place in the upper RAM (README.md, "The trace
 * code"). record.sh links it with the symbols of the US build's ELF (ld -R). The code runs at 0x10410000, the alias of
 * 0x80410000 that the boot code maps (init/Boot/Paging/pagesetup.s), so that a jal reaches it from game code and
 * back. The front end writes .text and .rodata at 0x80410000; .bss is cleared by dyn_orInit. oracle.py check fails if there is a .data section or if a part does not
 * fit, and orarun.py checks the addresses against its own (ORC_CODE, ORC_BSS). */
SECTIONS {
    . = 0x10410000;
    .text : { *(.text) }
    .rodata : { *(.rodata) *(.rodata.*) }
    .data : { *(.data) *(.sdata) }
    orc_codeEnd = .;
    . = 0x8041C000;
    .bss : { orc_bssStart = .; *(.bss) *(.sbss) *(.scommon) *(COMMON) orc_bssEnd = .; }
    /DISCARD/ : { *(.comment) *(.pdr) *(.mdebug) *(.gptab.*) *(.MIPS.abiflags) *(.gnu.attributes) *(.note.*) }
}
