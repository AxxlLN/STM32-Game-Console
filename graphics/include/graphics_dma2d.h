#ifndef CONSOLE_GRAPHICS_DMA2D_H
#define CONSOLE_GRAPHICS_DMA2D_H

#include "graphics.h"

typedef struct {
    uint32_t cr, isr, fg, bg, out, opfccr, nlr;
} GfxDma2dSnapshot;

typedef struct {
    volatile uint32_t irq_flags, irq_cycles, irq_count;
    uint32_t cache_cycles, setup_cycles, completed, errors, recoveries, timeouts;
    uint32_t started, timeout_cycles;
    uintptr_t destination;
    size_t destination_span;
    bool available, active, swap;
    volatile bool fault_valid;
    volatile GfxDma2dSnapshot fault;
} GfxDma2d;

/* Cortex-M7 adapter. A writable RAM vector table must already be installed. */
bool gfx_dma2d_init(GfxDma2d *dma, uint32_t cpu_hz, bool try_swap);
GfxBackend gfx_dma2d_backend(GfxDma2d *dma);
#endif
