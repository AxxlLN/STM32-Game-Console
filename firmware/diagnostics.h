#ifndef CONSOLE_FIRMWARE_DIAGNOSTICS_H
#define CONSOLE_FIRMWARE_DIAGNOSTICS_H

#include <stdint.h>

enum { CONSOLE_DIAG_MAGIC=0x50433230, CONSOLE_DIAG_VERSION=1 };

typedef struct {
    uint32_t magic, version, size, stage, fault, exception;
    uint32_t cpu_hz, lcd_hz, spi_profile, device, reset_flags, caches;
    uint32_t uptime_ms, polls, missed, max_poll_cycles, buttons_seen, buttons_released;
    uint32_t storage_result, sector_count, sd_hz, sd_width, mounted, filesystem;
    uint32_t spi_blocks, spi_errors, dma2d_jobs, dma2d_errors;
    uint32_t sd_errors, idma_errors, crc_errors, sd_timeouts, recoveries;
    uint32_t guards, frame_integrity, read_bps, write_bps, combined_bps, pipeline_fps_milli;
    uint32_t frames, intervals, combined_ms, combined_reads, overlap_spi_reads, overlap_dma2d_reads;
    uint32_t expected_crc, actual_crc, write_verified, queue_dropped;
    char temporary[16];
    uint32_t bounce_guard, overlap_checks;
} ConsoleDiagnostics;

_Static_assert(sizeof(ConsoleDiagnostics)==220, "console dump ABI");
extern volatile ConsoleDiagnostics console_diagnostics;
#endif
