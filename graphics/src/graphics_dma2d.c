#ifdef CONSOLE_RTOS
#include "system_core.h"
#endif
#include "graphics_dma2d.h"
#include "stm32h750xx.h"

#define IRQ_ERRORS (DMA2D_ISR_TEIF | DMA2D_ISR_CEIF | DMA2D_ISR_CAEIF)
#define CACHE_LINE 32U

static GfxDma2d *controller;

static bool axi(uintptr_t p, size_t n)
{
    return p >= 0x24000000U && p < 0x24080000U && n <= 0x24080000U - p;
}

static unsigned format(GfxFormat f)
{
    switch (f) {
    case GFX_ARGB8888: return 0;
    case GFX_RGB888: return 1;
    case GFX_RGB565: case GFX_RGB565_WIRE: return 2;
    case GFX_ARGB1555: return 3;
    case GFX_ARGB4444: return 4;
    default: return 7;
    }
}

static bool supported(const GfxSurface *s, GfxRect r, bool copy_source)
{
    unsigned bpp = gfx_pixel_bytes(s->format);
    uintptr_t addr = (uintptr_t)gfx_native_pixel(s, r.x, r.y);
    const uintptr_t start=(uintptr_t)s->pixels;
    bool reachable=axi(start,s->capacity);
#ifdef CONSOLE_RTOS
    /* Stage 20.2 confines D2 access to source reads by the M2M copy path. */
    if (copy_source && start>=0x30000000U && start<0x30040000U)
        reachable=s->capacity<=0x30040000U-start;
#else
    (void)copy_source;
#endif
    return reachable &&
           !(((uintptr_t)s->pixels | s->capacity) & (CACHE_LINE - 1U)) &&
           (bpp == 3U || addr % bpp == 0) && s->stride % bpp == 0 &&
           s->stride / bpp - r.w <= 0x3fffU && r.w <= 0x3fff && r.h <= 0xffff;
}

static uintptr_t cache_range(const GfxSurface *s, GfxRect r, size_t *bytes)
{
    uintptr_t start = (uintptr_t)gfx_native_pixel(s, r.x, r.y) & ~(uintptr_t)31U;
    uintptr_t end = (uintptr_t)gfx_native_pixel(s, r.x + r.w, r.y + r.h - 1);
    *bytes = ((end + 31U) & ~(uintptr_t)31U) - start;
    return start;
}

static void clean(const GfxSurface *s, GfxRect r)
{
    size_t count;
    uintptr_t p = cache_range(s, r, &count);
    SCB_CleanDCache_by_Addr((void *)p, count);
}

static void capture(volatile GfxDma2dSnapshot *s, uint32_t status)
{
    s->isr = status;
    s->cr = DMA2D->CR;
    s->fg = DMA2D->FGMAR;
    s->bg = DMA2D->BGMAR;
    s->out = DMA2D->OMAR;
    s->opfccr = DMA2D->OPFCCR;
    s->nlr = DMA2D->NLR;
}

static void interrupt(void)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t status = DMA2D->ISR;
    if ((status & IRQ_ERRORS) && !controller->fault_valid) {
        capture(&controller->fault, status);
        controller->fault_valid = true;
    }
    controller->irq_flags |= status;
    ++controller->irq_count;
    DMA2D->IFCR = status & 0x3fU;
    (void)DMA2D->ISR;
    __DSB();
    controller->irq_cycles += DWT->CYCCNT - start;
#ifdef CONSOLE_RTOS
    system_dma2d_irq();
#endif
}

static void reset(void)
{
    RCC->AHB3RSTR |= RCC_AHB3RSTR_DMA2DRST;
    (void)RCC->AHB3RSTR;
    RCC->AHB3RSTR &= ~RCC_AHB3RSTR_DMA2DRST;
    (void)RCC->AHB3RSTR;
    __DSB();
}

bool gfx_dma2d_init(GfxDma2d *d, uint32_t hz, bool swap)
{
    if (!d || !hz || !axi(SCB->VTOR, (16U + DMA2D_IRQn + 1U) * sizeof(uint32_t)))
        return false;
    *d = (GfxDma2d){.timeout_cycles = hz / 4U, .swap = swap};
    controller = d;
    RCC->AHB3ENR |= RCC_AHB3ENR_DMA2DEN;
    (void)RCC->AHB3ENR;
    reset();
    if (DMA2D->CR & DMA2D_CR_START) return false;
    volatile uint32_t *entry = (volatile uint32_t *)SCB->VTOR + 16 + DMA2D_IRQn;
    *entry = (uintptr_t)interrupt;
    SCB_CleanDCache_by_Addr((void *)entry, sizeof(*entry));
    __DSB(); __ISB();
    NVIC_ClearPendingIRQ(DMA2D_IRQn);
    NVIC_SetPriority(DMA2D_IRQn, 7); /* SPI DMA uses priority 5. */
    NVIC_EnableIRQ(DMA2D_IRQn);
    d->available = true;
    return true;
}

static uint32_t output_color(GfxFormat f, uint32_t c)
{
    if (f == GFX_RGB565 || f == GFX_RGB565_WIRE) return gfx_rgb565(c);
    if (f == GFX_ARGB1555)
        return ((c >> 16) & 0x8000U) | ((c >> 9) & 0x7c00U) | ((c >> 6) & 0x3e0U) | ((c >> 3) & 31U);
    if (f == GFX_ARGB4444)
        return ((c >> 16) & 0xf000U) | ((c >> 12) & 0xf00U) | ((c >> 8) & 0xf0U) | ((c >> 4) & 15U);
    return c;
}

static GfxResult start(void *context, const GfxOp *o)
{
    GfxDma2d *d = context;
    if (!d || !gfx_operation_valid(o)) return GFX_INVALID;
    if (d->active) return GFX_BUSY;
    if (!d->available) return GFX_UNSUPPORTED;
    if (DMA2D->CR & DMA2D_CR_START) return GFX_BUSY;
    const GfxRect r = o->target, fg = o->source, bg = o->background;
    const bool source = o->mode != GFX_FILL, blend = o->mode == GFX_BLEND;
    const bool wire = o->dst.format == GFX_RGB565_WIRE, swap = wire && o->mode != GFX_COPY;
    if (!supported(&o->dst, r, false) || (swap && (!d->swap || (r.w & 1))) ||
        (source && (o->dst.landscape != o->fg.landscape || !supported(&o->fg, fg, o->mode == GFX_COPY) ||
                    (o->fg.format == GFX_RGB565_WIRE && o->mode != GFX_COPY) ||
                    gfx_overlap(&o->dst, r, &o->fg, fg))) ||
        (blend && (o->dst.landscape != o->bg.landscape || !supported(&o->bg, bg, false) ||
                   o->bg.format == GFX_RGB565_WIRE || gfx_overlap(&o->dst, r, &o->bg, bg))))
        return GFX_UNSUPPORTED;

    uint32_t time = DWT->CYCCNT;
    d->destination = cache_range(&o->dst, r, &d->destination_span);
    if (source) clean(&o->fg, fg);
    if (blend) clean(&o->bg, bg);
    SCB_CleanInvalidateDCache_by_Addr((void *)d->destination, d->destination_span);
    __DSB();
    d->cache_cycles += DWT->CYCCNT - time;
    time = DWT->CYCCNT;

    DMA2D->IFCR = 0x3fU;
    NVIC_ClearPendingIRQ(DMA2D_IRQn);
    d->irq_flags = 0;
    if (source) {
        DMA2D->FGMAR = (uintptr_t)gfx_native_pixel(&o->fg, fg.x, fg.y);
        DMA2D->FGOR = o->fg.stride / gfx_pixel_bytes(o->fg.format) - fg.w;
        DMA2D->FGPFCCR = format(o->fg.format);
    }
    if (blend) {
        DMA2D->BGMAR = (uintptr_t)gfx_native_pixel(&o->bg, bg.x, bg.y);
        DMA2D->BGOR = o->bg.stride / gfx_pixel_bytes(o->bg.format) - bg.w;
        DMA2D->BGPFCCR = format(o->bg.format);
    }
    DMA2D->OMAR = (uintptr_t)gfx_native_pixel(&o->dst, r.x, r.y);
    DMA2D->OOR = o->dst.stride / gfx_pixel_bytes(o->dst.format) - r.w;
    DMA2D->OPFCCR = format(o->dst.format) | (swap ? DMA2D_OPFCCR_SB : 0);
    DMA2D->OCOLR = output_color(o->dst.format, o->argb);
    DMA2D->NLR = ((uint32_t)r.w << DMA2D_NLR_PL_Pos) | (uint32_t)r.h;
    static const unsigned modes[] = {3, 0, 1, 2};
    d->started = DWT->CYCCNT;
    d->active = true;
    __DSB();
    DMA2D->CR = (modes[o->mode] << DMA2D_CR_MODE_Pos) | DMA2D_CR_TCIE |
                DMA2D_CR_TEIE | DMA2D_CR_CEIE | DMA2D_CR_CAEIE | DMA2D_CR_START;
    d->setup_cycles += DWT->CYCCNT - time;
    return GFX_PENDING;
}

static GfxResult poll(void *context)
{
    GfxDma2d *d = context;
    if (!d || !d->active) return GFX_INVALID;
    unsigned flags = d->irq_flags;
    bool done = (flags & DMA2D_ISR_TCIF) && !(DMA2D->CR & DMA2D_CR_START);
    bool expired = DWT->CYCCNT - d->started >= d->timeout_cycles;
    if (!done && !expired && !(flags & IRQ_ERRORS)) return GFX_PENDING;

    bool error = (flags & IRQ_ERRORS) || !done;
    if (error) {
        NVIC_DisableIRQ(DMA2D_IRQn);
        if (!d->fault_valid) {
            capture(&d->fault, DMA2D->ISR | flags);
            d->fault_valid = true;
        }
        ++d->errors;
        if (!done && expired) ++d->timeouts;
        DMA2D->CR |= DMA2D_CR_ABORT;
        /* The isolated backend owns DMA2D, so a peripheral reset quiesces it
           synchronously without waiting for a possibly wedged AXI request. */
        reset();
        d->available = !(DMA2D->CR & DMA2D_CR_START);
        if (!d->available) return GFX_BUSY; /* Leave ownership locked. */
        ++d->recoveries;
        NVIC_ClearPendingIRQ(DMA2D_IRQn);
        NVIC_EnableIRQ(DMA2D_IRQn);
    }
    uint32_t time = DWT->CYCCNT;
    __DSB();
    SCB_InvalidateDCache_by_Addr((void *)d->destination, d->destination_span);
    __DSB();
    d->cache_cycles += DWT->CYCCNT - time;
    d->active = false;
    if (error) return expired && !done ? GFX_TIMEOUT : GFX_FAULT;
    ++d->completed;
    return GFX_OK;
}

GfxBackend gfx_dma2d_backend(GfxDma2d *dma)
{
    return (GfxBackend){dma, start, poll};
}
