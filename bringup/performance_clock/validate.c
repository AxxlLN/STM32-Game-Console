#include "validate.h"

uint32_t performance_integer(volatile uint32_t seed)
{
    uint32_t value = seed;
    for (uint32_t i = 0; i < 4096U; ++i)
        value = (value * 1664525U + 1013904223U) ^ (i << 11);
    return value;
}

uint32_t performance_pattern(uint32_t address, uint32_t salt)
{
    return address * 0x9e3779b1U ^ salt;
}

uint32_t performance_fpu_bits(float f, double d)
{
    /* Volatile locals prevent constant propagation across iterations. All
       operands and sums are exactly representable in IEEE binary32/binary64. */
    volatile float a = f;
    volatile double b = d;
    for (unsigned i = 0; i < 1024; ++i) {
        a = a + f * 0.5f;
        b = b - d * 0.25;
    }
    union { float number; uint32_t word; } single = { .number = a };
    return b == -127.5 ? single.word : 0;
}

bool performance_dma_counts(uint32_t stage, uint32_t frames, uint32_t partials,
                            uint32_t blocks, uint32_t tc_irqs, uint32_t faults, uint32_t errors)
{
    return stage == 7 && frames == 80 && partials == 152 && blocks == 675 &&
           tc_irqs == blocks && !faults && !errors;
}
