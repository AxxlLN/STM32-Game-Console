#ifndef DISPLAY_DMA_RENDER_H
#define DISPLAY_DMA_RENDER_H
#include <stdint.h>

enum DmaPattern {
    DRAW_RED, DRAW_GREEN, DRAW_BLUE, DRAW_WHITE, DRAW_BLACK, DRAW_BARS, DRAW_CHECKER
};

void dma_render_row(uint8_t *row, enum DmaPattern pattern, unsigned y);
void dma_render_solid(uint8_t *data, unsigned pixels, uint16_t color);
#endif
