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
        ASSERT(. <= 0x24058000, "Stage 14 BSS overlaps performance diagnostics");
        . = ABSOLUTE(0x24058000);
        KEEP(*(.highspeed_diag))
        . = ABSOLUTE(0x24059000);
        KEEP(*(.performance_diag))
        . = ABSOLUTE(0x24059800);
        KEEP(*(.performance_dma_diag))
        . = ABSOLUTE(0x2405a000);
        KEEP(*(.graphics_diag))
        . = ALIGN(8);
        _ebss = .;
    } > AXI

    .performance_scratch 0x2405b000 (NOLOAD) : {
        _performance_axi = .;
        . += 8192;
        _performance_axi_end = .;
    } > AXI
    ASSERT(bringup_graphics_dma2d == 0x2405a000 && bringup_display_highspeed == 0x24058000 && bringup_performance_clock == 0x24059000 && bringup_display_dma == 0x24059800,
           "Stage 14 SWD addresses")
    ASSERT(_ebss == _performance_axi && _performance_axi_end <= _stack_bottom,
           "Stage 14 AXI scratch overlaps active memory")

    ASSERT(ADDR(.isr_vector) == ORIGIN(FLASH), "Invalid vector location")
    ASSERT(((_estack | _stack_bottom) & 7) == 0, "Stack alignment")
    ASSERT(((_sidata | _sdata | _edata | _sbss | _ebss) & 7) == 0, "AXI ECC word alignment")
    ASSERT(_ebss <= _stack_bottom, "AXI SRAM overlaps stack")
}
