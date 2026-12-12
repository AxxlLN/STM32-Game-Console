#ifndef PERFORMANCE_CLOCK_RECORD_H
#define PERFORMANCE_CLOCK_RECORD_H

#include <stddef.h>
#include <stdint.h>

#define PERFORMANCE_MAGIC 0x50434c32U
#define PERFORMANCE_BANKS 7U
#define PERFORMANCE_SAMPLE_BYTES 8192U

enum PerformanceStage {
    PERF_SUPPLY = 1, PERF_HSI, PERF_VOLTAGE, PERF_FLASH, PERF_HSE, PERF_PLL_CONFIG,
    PERF_PLL_LOCK, PERF_BUSES, PERF_SYSCLK, PERF_CLOCK_CHECK, PERF_MEMORY,
    PERF_CACHE, PERF_DISPLAY, PERF_DMA, PERF_DONE
};

enum PerformanceError {
    PERF_BAD_REVISION = 0x100, PERF_CLOCK_REGISTER, PERF_MEMORY_DATA, PERF_CPU_DATA,
    PERF_FPU_DATA, PERF_DWT, PERF_CACHE_STATE, PERF_DMA_RESULT, PERF_EXCEPTION
};

typedef struct {
    uint32_t cr, cfgr, d1cfgr, d2cfgr, d3cfgr, pllckselr, pllcfgr;
    uint32_t pll1divr, pll2divr, pll3divr, d2ccip1r, apb4enr, ahb2enr, cifr;
    uint32_t pwr_cr3, pwr_csr1, pwr_d3cr, flash_acr, syscfg_pwrcr;
    uint32_t ccr, cpacr, cfsr, hfsr, itcmcr, dtcmcr, vtor, mpu_ctrl;
} PerformanceRegisters;

typedef struct {
    uint32_t address, bytes, passed, write_cycles, read_cycles, fill_cycles, copy_cycles;
} PerformanceMemory;

typedef struct {
    uint32_t magic, version, size, stage, status, error, idcode, reset_flags;
    uint32_t target_hz, cpu_hz, sysclk_hz, hclk_hz, apb_hz[4], timer_hz[2];
    uint32_t spi_hz, spi_kernel_hz, vos, latency, wrhighfreq, icache, dcache;
    uint32_t dwt_cycles, integer_cycles, integer_result, fpu_cycles, fpu_bits;
    uint32_t render_cycles, render_frames, render_bytes, frame_checked_mask;
    uint32_t first_stage, first_addr, first_mask, first_expected, first_actual, exception;
    uint32_t entered, fallback_hsi;
    PerformanceRegisters latest, first;
    PerformanceMemory memory[PERFORMANCE_BANKS];
    uint32_t reserved[367];
} PerformanceRecord;

_Static_assert(offsetof(PerformanceRecord, latest) == 168U &&
               offsetof(PerformanceRecord, first) == 276U &&
               offsetof(PerformanceRecord, memory) == 384U &&
               sizeof(PerformanceRecord) == 2048U, "Performance SWD ABI");

#endif
