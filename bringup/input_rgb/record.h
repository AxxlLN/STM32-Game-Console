#ifndef STAGE15_RECORD_H
#define STAGE15_RECORD_H
#include "../../input/include/input.h"
#define INPUT15_MAGIC 0x494e5035U

typedef struct {
    uint32_t magic, version, size, stage, status, error, cpu, spi_hz;
    uint32_t raw_mask, stable_mask, tested_buttons_mask, pressed_mask, released_mask, held_mask, noisy_mask;
    uint32_t combinations, rgb_tested_mask, rgb_confirmed_mask, rgb_current_state, rgb_mode, rgb_active_low;
    uint32_t last_event, last_timestamp, last_held_ms;
    uint32_t max_simultaneous_buttons, queue_high_watermark, queue_overflows, dropped_events;
    uint32_t polling_count, polling_max_interval, polling_mean_cycles, polling_missed, debounce_max_ms;
    uint32_t graphics_errors, dma2d_errors, spi_errors, frames, full_frames, full_pipeline_fps_milli;
    uint32_t dirty_presents, full_mean_cycles, gpio_mean_cycles, debounce_mean_cycles, event_mean_cycles;
    uint32_t enqueue_mean_cycles, dequeue_mean_cycles, rgb_mean_cycles, polling_hz_milli;
    uint32_t press_count[10], release_count[10], hold_count[10], repeat_count[10], max_hold_ms[10];
    uint32_t raw_transition_count[10], debounce_rejected_count[10];
    uint32_t first_error_snapshot[12];
    uint32_t frame_integrity, syscfg_pmcr;
    uint32_t reserved[124];
} InputRgbRecord;
_Static_assert(sizeof(InputRgbRecord)==1024, "Stage 15 SWD ABI");
#endif
