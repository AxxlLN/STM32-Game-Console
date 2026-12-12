#ifndef STAGE14_TRANSPORT_H
#define STAGE14_TRANSPORT_H
#include "graphics.h"
#include "../display_dma/job.h"

typedef struct {
    DmaJob job;
    DmaSlot slot;
    const GfxSurface *surface;
    GfxDirty dirty;
    unsigned index, rows;
    GfxRect window;
    bool full;
    _Alignas(32) uint8_t strip[DMA_LCD_W * 8U * 2U];
} GraphicsSpi;

GfxTransport graphics_spi(GraphicsSpi *spi);
#endif
