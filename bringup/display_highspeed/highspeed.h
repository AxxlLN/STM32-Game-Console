#ifndef DISPLAY_HIGHSPEED_H
#define DISPLAY_HIGHSPEED_H

#include "../display_dma/diagnostics.h"

#define HIGH_MAGIC 0x48535031U
#define HIGH_SAMPLES 128U
#define HIGH_W 320U
#define HIGH_H 240U

enum HighStage { HIGH_BOOT = 1, HIGH_VISUAL, HIGH_INTEGRITY, HIGH_RENDER, HIGH_TRANSPORT,
                 HIGH_PIPELINE, HIGH_PARTIAL, HIGH_STRESS, HIGH_DONE };
enum HighStatus { HIGH_RUNNING = 1, HIGH_PASS, HIGH_FAILED, HIGH_BELOW_TARGET };
enum HighPattern { HIGH_RED, HIGH_GREEN, HIGH_BLUE, HIGH_WHITE, HIGH_BLACK, HIGH_BARS,
                   HIGH_HLINES, HIGH_VLINES, HIGH_CHECKER1, HIGH_CHECKER8, HIGH_GRADIENT,
                   HIGH_RANDOM, HIGH_RECT, HIGH_ANIMATION };
enum HighMetric { METRIC_RENDER, METRIC_TRANSPORT, METRIC_PIPELINE, METRIC_PARTIAL, HIGH_METRICS };

typedef struct {
    uint64_t elapsed, render, clean, setup, foreground, irq, gaps;
    uint32_t count, payload, blocks, failures;
    uint32_t samples[HIGH_SAMPLES];
} HighMetricData;

typedef struct {
    uint32_t version, target_seconds, wraps, interval_max;
    uint64_t bytes, full_cycles, partial_cycles;
    uint32_t full_min, full_max, partial_min, partial_max, full_samples, partial_samples;
    uint32_t blocks, tc_irqs, dma_faults, dma_error_irqs, spi_errors, recoveries, failed_frames;
    uint32_t integrity[2], reserved;
} HighStressData;

static inline uint32_t high_cycle_delta(uint32_t mark, uint32_t now)
{
    return now - mark;
}

typedef struct {
    uint32_t magic, version, size, stage, status, error, idcode, reset_flags;
    uint32_t cpu, hclk, requested_sck, actual_sck, kernel, prescaler, mux, cache_flags;
    uint32_t pll_m, pll_n, pll_p, pll_q, pll_r, pll_vco, pattern, in_frame;
    uint32_t completed, failed, partials, integrity_checks[2], hash_before[2], hash_after[2];
    uint32_t stress_requested, stress_frames, stress_partials, target_met, last_stage;
    uint32_t last_error, exception, recovery_attempts, spi_errors, sck_speed, stress_status;
    uint64_t stress_cycles;
    DmaSnapshot last_failure;
    HighMetricData metrics[HIGH_METRICS];
    uint32_t static_case, static_total, static_frame, static_hold_ms;
    HighStressData stress;
    uint32_t reserved[344];
} HighspeedRecord;

_Static_assert(offsetof(HighspeedRecord, last_failure) == 184U &&
               offsetof(HighspeedRecord, metrics) == 264U &&
               offsetof(HighspeedRecord, static_case) == 2600U &&
               offsetof(HighspeedRecord, stress) == 2616U && sizeof(HighStressData) == 104U &&
               sizeof(HighMetricData) == 584U && sizeof(HighspeedRecord) == 4096U,
               "high-speed SWD layout");

extern volatile HighspeedRecord bringup_display_highspeed;

typedef struct {
    uint32_t sck, kernel;
    uint8_t n, p, divisor, mux;
} HighClock;

/* Diagnostic ABI: 1–7 reuse Stage 11 word profiles. */
#define HIGH_DMA_HALF_ID 4
#define HIGH_DMA_OPTIMIZED_ID 8
extern const DmaProfile high_optimized_dma_profile;
bool high_dma_half_ready(unsigned fifo_status);
HighClock high_clock(uint32_t sck);
void high_render_row(uint8_t *row, unsigned native_y, enum HighPattern pattern, uint32_t frame);
uint32_t high_hash(const uint8_t *data, unsigned count);
bool high_fps_target(uint64_t elapsed, unsigned frames, uint32_t core);
void highspeed_exception_snapshot(void);
void highspeed_record_stop(unsigned error, unsigned exception);
void highspeed_trace_setup(uint32_t cycles, uint32_t clean);
void highspeed_trace_complete(uint32_t now);
void highspeed_trace_start(uint32_t now);
void highspeed_trace_close(void);

#endif
