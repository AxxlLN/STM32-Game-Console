ENTRY(Reset_Handler)

MEMORY {
    FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 128K
    AXI (rwx)  : ORIGIN = 0x24000000, LENGTH = 512K
}

_estack = ORIGIN(AXI) + LENGTH(AXI);
_stack_bottom = _estack - 2K;

SECTIONS {
    .isr_vector : {
        KEEP(*(.isr_vector))
    } > FLASH
    .text : {
        *(.text .text.*)
        *(.rodata .rodata.*)
    } > FLASH
    .ARM.exidx : { *(.ARM.exidx .ARM.exidx.*) } > FLASH
    .data : ALIGN(8) {
        _sdata = .;
        *(.data .data.*)
        . = ALIGN(8);
        _edata = .;
    } > AXI AT> FLASH
    _sidata = LOADADDR(.data);
    .bss (NOLOAD) : ALIGN(8) {
        _sbss = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(8);
        _ebss = .;
    } > AXI

    ASSERT(ADDR(.isr_vector) == ORIGIN(FLASH), "Invalid vector location")
    ASSERT(((_estack | _stack_bottom) & 7) == 0, "Stack alignment")
    ASSERT(((_sidata | _sdata | _edata | _sbss | _ebss) & 7) == 0, "AXI ECC word alignment")
    ASSERT(_ebss <= _stack_bottom, "AXI SRAM overlaps stack")
}
