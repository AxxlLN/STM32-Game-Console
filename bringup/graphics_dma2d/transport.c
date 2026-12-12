#include "transport.h"

static GfxResult push(GraphicsSpi *s)
{
    unsigned left = s->window.h - s->rows;
    unsigned n = s->full || left < 8U ? left : 8U;
    unsigned rowbytes = 2U * s->window.w;
    s->slot.data = s->full ? s->surface->pixels : s->strip;
    if (!dma_slot_render(&s->slot, n * rowbytes)) return GFX_FAULT;
    if (!s->full) {
        for (unsigned y = 0; y < n; ++y) {
            const uint8_t *p = gfx_native_pixel(s->surface, s->window.x, s->window.y + s->rows + y);
            for (unsigned x = 0; x < rowbytes; ++x) s->strip[y * rowbytes + x] = p[x];
        }
    }
    if (!dma_slot_publish(&s->slot) || dma_job_submit(&s->job, &s->slot)) return GFX_FAULT;
    s->rows += n;
    return GFX_PENDING;
}

static GfxResult window(GraphicsSpi *s)
{
    GfxRect r = s->full ? (GfxRect){0,0,DMA_LCD_W,DMA_LCD_H} :
        gfx_native_rect(s->surface, s->dirty.rect[s->index]);
    if (!s->full) {
        unsigned right = ((unsigned)(r.x + r.w) + 15U) & ~15U;
        r.x &= ~15;
        r.w = right - (unsigned)r.x;
    }
    if (dma_job_begin(&s->job, r.x, r.y, r.w, r.h)) return GFX_FAULT;
    s->rows = 0;
    s->window = r;
    return push(s);
}

static GfxResult start(void *arg, const GfxSurface *surface, const GfxDirty *dirty)
{
    GraphicsSpi *s = arg;
    if (s->job.state != JOB_IDLE) return GFX_BUSY;
    if (!surface || !dirty || !surface->landscape || surface->width != DMA_LCD_H ||
        surface->height != DMA_LCD_W || surface->format != GFX_RGB565_WIRE ||
        surface->stride != DMA_LCD_W * 2U || dirty->count > GFX_DIRTY_MAX)
        return GFX_INVALID;
    if (!dirty->full && !dirty->count) return GFX_OK;
    s->surface = surface;
    s->dirty = *dirty;
    if (!dirty->full)
        for (unsigned i = 0; i < dirty->count; ++i)
            if (!gfx_clip(surface, &s->dirty.rect[i])) return GFX_INVALID;
    s->full = dirty->full;
    s->index = 0;
    return window(s);
}

static GfxResult poll(void *arg)
{
    GraphicsSpi *s = arg;
    dma_job_poll(&s->job);
    if (s->job.state == JOB_FAILED) return GFX_FAULT;
    if (s->job.state == JOB_READY) return push(s);
    if (s->job.state == JOB_IDLE) {
        if (!s->full && ++s->index < s->dirty.count) return window(s);
        return GFX_OK;
    }
    if (s->job.state == JOB_SHIFT) {
        uint32_t start = dma_hw_cycles();
        for (unsigned i = 0; i < 2500U && dma_hw_cycles() - start < s->job.core_hz / 250000U; ++i) {}
    }
    return GFX_PENDING;
}

static uint32_t cycles(void *arg)
{
    (void)arg;
    return dma_hw_cycles();
}

GfxTransport graphics_spi(GraphicsSpi *spi)
{
    return (GfxTransport){spi, start, poll, cycles};
}
