#ifndef CONSOLE_RTOS_RECORD_H
#define CONSOLE_RTOS_RECORD_H
#include <stdint.h>
#include <stddef.h>

#define SYSTEM_RECORD_MAGIC UINT32_C(0x52544f53)
#define SYSTEM_RECORD_VERSION 1U

typedef struct {
    uint32_t magic, version, size, scheduler, uptime, cpu_hz, cpuid, vtor, prigroup, basepri_limit;
    uint32_t tasks, fpu_mask, input_hz_milli, polls, missed, poll_max_cycles, input_drops;
    uint32_t input_queue_max, input_queue_overflow, storage_queue_max, storage_queue_overflow;
    uint32_t pipeline_fps_milli, frames, spi_blocks, dma2d_jobs, read_bps, combined_bps;
    uint32_t spi_errors, dma2d_errors, sd_errors, idma_errors, crc_errors, sd_timeouts, storage_status;
    uint32_t frame_guards, storage_guards, frame_integrity, idle_entries;
    uint32_t assertion_line, stack_overflows, fault, ipsr, cfsr, hfsr, mmfar, bfar, shcsr, msp, psp;
    uint32_t executions[5], stack_words[5], high_water[5], priorities[5];
    char assert_file[64], overflow_task[16];
    uint32_t msp_guard;
} SystemRecord;

_Static_assert(sizeof(SystemRecord)==360 && offsetof(SystemRecord,executions)==196 &&
               offsetof(SystemRecord,assert_file)==276,"RTOS record ABI");
extern volatile SystemRecord system_record;
#endif
