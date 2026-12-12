#ifndef PERFORMANCE_CLOCK_H
#define PERFORMANCE_CLOCK_H

#include "record.h"
#include <stdbool.h>

extern volatile PerformanceRecord bringup_performance_clock;
void performance_begin(void);
void performance_enter(enum PerformanceStage stage);
void performance_capture(void);
bool performance_wait(const volatile uint32_t *reg, uint32_t mask, uint32_t expected, unsigned ms);
void performance_validate_memory_cpu(void);
void performance_enable_caches(void);
void performance_benchmark_render(uint8_t *frame);
void performance_fail(unsigned error, const volatile uint32_t *reg, uint32_t mask,
                      uint32_t expected, uint32_t actual);
_Noreturn void performance_stop(unsigned error);
void performance_finish(void);
void performance_install_fault_vectors(void);

#endif
