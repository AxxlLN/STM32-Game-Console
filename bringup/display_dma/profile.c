#include "profile.h"

const DmaProfile *dma_profile(unsigned id)
{
    static const DmaProfile profiles[DMA_PROFILE_COUNT] = {
        {1, 1, 2, 16, 1, false}, /* control: v3 hardware configuration */
        {4, 1, 2, 16, 1, false}, /* word: default; only MSIZE differs from control */
        {4, 4, 2, 16, 1, false},
        {4, 1, 3, 16, 1, false},
        {4, 1, 2,  8, 1, false},
        {4, 1, 2, 16, 4, false},
        {4, 1, 2, 16, 8, false},
        {4, 1, 2, 16, 1, true},
    };
    return id < DMA_PROFILE_COUNT ? &profiles[id] : 0;
}

bool dma_profile_supports(const DmaProfile *p, uintptr_t address, unsigned count)
{
    if (!p || (p->memory_bytes != 1 && p->memory_bytes != 4) ||
        (p->memory_beats != 1 && p->memory_beats != 4) ||
        (p->dma_threshold_bytes != 8 && p->dma_threshold_bytes != 16) ||
        (p->spi_frames != 1 && p->spi_frames != 4 && p->spi_frames != 8) ||
        (p->prime_spi && p->spi_frames != 1) || p->priority > 3)
        return false;

    unsigned burst_bytes = p->memory_bytes * p->memory_beats;
    return p->dma_threshold_bytes % burst_bytes == 0 &&
           count >= 32 && count <= UINT16_MAX &&
           count % burst_bytes == 0 && count % p->spi_frames == 0 &&
           address % burst_bytes == 0;
}
