#include "render.h"
#include "job.h"

void dma_render_solid(uint8_t *data, unsigned pixels, uint16_t color)
{
    uint8_t msb = color >> 8, lsb = color;
    for (unsigned x = 0; x < pixels; ++x) {
        *data++ = msb;
        *data++ = lsb;
    }
}

void dma_render_row(uint8_t *row, enum DmaPattern pattern, unsigned y)
{
    static const uint16_t colors[] = {0xf800, 0x07e0, 0x001f, 0xffff, 0x0000};
    static const uint16_t bars[] = {0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f, 0xffff, 0x0000};
    if (pattern <= DRAW_BLACK) {
        dma_render_solid(row, DMA_LCD_W, colors[pattern]);
    } else if (pattern == DRAW_BARS) {
        for (unsigned i = 0; i < 8U; ++i)
            dma_render_solid(row + i * 60U, 30, bars[i]);
    } else {
        for (unsigned x = 0; x < DMA_LCD_W; x += 16U)
            dma_render_solid(row + x * 2U, 16U, ((x / 16U + y / 16U) & 1U) ? 0xffffU : 0);
    }
}
