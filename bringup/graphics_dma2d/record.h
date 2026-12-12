#ifndef STAGE14_RECORD_H
#define STAGE14_RECORD_H
#include "graphics_dma2d.h"

#define GFX14_MAGIC 0x47584634U
#define GFX14_SAMPLES 24U
enum { G14_SWAP = 16, G14_FULL, G14_PARTIAL, G14_MIXED, G14_CACHE, G14_SETUP, G14_IRQ,
       G14_SWAP_ACTIVE, G14_CACHE_ACTIVE, G14_SETUP_ACTIVE, G14_IRQ_ACTIVE, G14_METRICS };
typedef struct {
    uint32_t pixels, bytes, count, errors;
    uint32_t samples[GFX14_SAMPLES];
} GraphicsMetric;

typedef struct {
    uint32_t magic, version, size, stage, status, error, idcode, cpu;
    uint32_t sck, frame_base[2], spi_blocks, spi_faults, frames, partials, concurrent;
    uint32_t dma_jobs, dma_errors, dma_irqs, dma_timeouts, dma_recoveries, swap_ok, comparison_errors;
    uint32_t asset_ok, target_met, fallback, guards, first_mismatch, expected, actual, mode, sample;
    GfxDma2dSnapshot fault;
    GraphicsMetric stats[G14_METRICS];
    uint32_t frame_integrity, format_checks;
    uint32_t reserved[227];
} GraphicsRecord;

_Static_assert(offsetof(GraphicsRecord, stats) == 156 && sizeof(GraphicsRecord) == 4096, "Stage 14 SWD ABI");
extern volatile GraphicsRecord bringup_graphics_dma2d;
#endif
