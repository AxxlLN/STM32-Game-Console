/* Game SDK v1: all mapped bytes belong to one of these two 64 KiB AXI windows. */
ENTRY(game_entry)
MEMORY {
    CODE (rx) : ORIGIN = 0x2405d000, LENGTH = 64K
    DATA (rw) : ORIGIN = 0x2406d000, LENGTH = 64K
}
PHDRS {
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    .text : ALIGN(4) {
        LONG(0x314b4453) /* SDK1 */
        KEEP(*(.text.game_entry))
        *(.text .text.* .rodata .rodata.*)
    } > CODE :code
    .data : ALIGN(4) { *(.data .data.*) } > DATA :data
    .bss (NOLOAD) : ALIGN(4) { *(.bss .bss.* COMMON) } > DATA :data
    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .note.GNU-stack) }
}
