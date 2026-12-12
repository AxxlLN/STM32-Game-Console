#ifndef DISPLAY_DMA_PROFILE_H
#define DISPLAY_DMA_PROFILE_H

#include <stdbool.h>
#include <stdint.h>

enum { DMA_PROFILE_COUNT = 8 };

typedef struct {
    uint8_t memory_bytes, memory_beats, priority, dma_threshold_bytes, spi_frames;
    bool prime_spi;
} DmaProfile;

const DmaProfile *dma_profile(unsigned id);
bool dma_profile_supports(const DmaProfile *profile, uintptr_t address, unsigned count);

#endif
