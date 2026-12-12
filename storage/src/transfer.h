#ifndef STORAGE_TRANSFER_H
#define STORAGE_TRANSFER_H

#include "storage.h"

static inline bool storage_elapsed(uint32_t now, uint32_t start, uint32_t period)
{
    return now - start >= period;
}

static inline uint32_t storage_batch(uint32_t count)
{
    return count > STORAGE_BATCH / STORAGE_BLOCK ? STORAGE_BATCH / STORAGE_BLOCK : count;
}

static inline bool storage_sector_span(uint32_t sector, uint32_t count, uint32_t total)
{
    return count && sector < total && count <= total - sector;
}

static inline bool storage_dma_span(uintptr_t address, size_t bytes)
{
    return !(address & 31U) && !(bytes & 31U) && bytes && address >= 0x24000000U &&
           address < 0x24080000U && bytes <= 0x24080000U - address;
}
#endif
