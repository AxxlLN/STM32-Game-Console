#ifndef PERFORMANCE_VALIDATE_H
#define PERFORMANCE_VALIDATE_H

#include <stdbool.h>
#include <stdint.h>

#define PERF_INTEGER_EXPECTED 0x2a75b000U
uint32_t performance_integer(volatile uint32_t seed);
uint32_t performance_pattern(uint32_t address, uint32_t salt);
uint32_t performance_fpu_bits(float f, double d);
bool performance_dma_counts(uint32_t stage, uint32_t frames, uint32_t partials,
                            uint32_t blocks, uint32_t tc_irqs, uint32_t faults, uint32_t errors);

#endif
