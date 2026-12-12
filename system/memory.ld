ENTRY(Reset_Handler)

MEMORY {
    FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 128K
    DTCM (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
    D2 (rw)   : ORIGIN = 0x30000000, LENGTH = 256K
    AXI (rwx)  : ORIGIN = 0x24000000, LENGTH = 512K
}

_estack = ORIGIN(AXI) + LENGTH(AXI);
_stack_bottom = _estack - 4K;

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
        ASSERT(. <= 0x24058000, "Stage 19 BSS overlaps performance diagnostics");
        . = ABSOLUTE(0x24058000);
        KEEP(*(.highspeed_diag))
        . = ABSOLUTE(0x24059000);
        KEEP(*(.performance_diag))
        . = ABSOLUTE(0x24059800);
        KEEP(*(.performance_dma_diag))
        . = ALIGN(32);
        KEEP(*(.storage_diag))
        . = ALIGN(32);
        KEEP(*(.rtos_diag))
        . = ALIGN(32);
        KEEP(*(.xmb_diag))
        . = ALIGN(32);
        KEEP(*(.battery_diag))
        . = ALIGN(32);
        KEEP(*(.game_diag))
        . = ABSOLUTE(0x2405b000);
        _ebss = .;
    } > AXI

    .performance_scratch 0x2405b000 (NOLOAD) : {
        _performance_axi = .;
        . += 8192;
        _performance_axi_end = .;
    } > AXI
    .game_code 0x2405d000 (NOLOAD) : {
        _game_code_start = .;
        . += 64K;
        _game_code_end = .;
    } > AXI
    .game_data 0x2406d000 (NOLOAD) : {
        _game_data_start = .;
        . += 64K;
        _game_data_end = .;
    } > AXI
    ASSERT(_game_code_start >= _performance_axi_end && _game_code_end <= _game_data_start &&
           _game_data_end <= _stack_bottom, "Game sections overlap system AXI memory")
    .rtos_ram (NOLOAD) : ALIGN(8) {
        _rtos_ram_start = .;
        *(.rtos_ram .rtos_ram.*)
        . = ALIGN(8);
        _rtos_ram_end = .;
    } > DTCM
    .wallpaper_cache (NOLOAD) : ALIGN(32) {
        _wallpaper_cache = .;
        . += 153600;
        _wallpaper_end = .;
        . += 43168;
        _wallpaper_workspace_end = .;
    } > D2
    ASSERT((_wallpaper_cache & 31) == 0 && _wallpaper_end - _wallpaper_cache == 153600, "Wallpaper D2 cache layout")
    ASSERT(SIZEOF(.rtos_ram) <= 80K, "System and XMB DTCM allocation budget")
    ASSERT(bringup_display_highspeed == 0x24058000 && bringup_performance_clock == 0x24059000 && bringup_display_dma == 0x24059800,
           "Stage 19 SWD addresses")
    ASSERT(_ebss == _performance_axi && _performance_axi_end <= _stack_bottom,
           "Stage 19 AXI scratch overlaps active memory")

    ASSERT(ADDR(.isr_vector) == ORIGIN(FLASH), "Invalid vector location")
    ASSERT(((_estack | _stack_bottom) & 7) == 0, "Stack alignment")
    ASSERT(((_sidata | _sdata | _edata | _sbss | _ebss) & 7) == 0, "AXI ECC word alignment")
    ASSERT(_ebss <= _stack_bottom, "AXI SRAM overlaps stack")
}
