#ifndef SD16_BENCHMARK_H
#define SD16_BENCHMARK_H

#include "storage.h"

/* Caller checks file_size >= span. The selected window always ends at or before EOF. */
static inline uint32_t sd16_read_offset(uint32_t file_size, uint32_t span, uint32_t position,
                                      unsigned sample, bool random)
{
    uint32_t last = file_size - span;
    if (!random) return position <= last ? position : 0;
    uint32_t blocks = last / STORAGE_BLOCK + 1U;
    return (((sample + 1U) * UINT32_C(0x9e3779b9)) % blocks) * STORAGE_BLOCK;
}

#endif
