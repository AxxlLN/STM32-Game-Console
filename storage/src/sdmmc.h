#ifndef STORAGE_SDMMC_H
#define STORAGE_SDMMC_H
#include "storage.h"
typedef struct {
    uint32_t mount_attempts, mount_failures, reads, writes, crc_errors, timeouts, idma_errors, recovery_count;
    uint32_t single_reads, multi_reads, failures, scan_timeouts;
    uint64_t read_bytes, written_bytes, cache_cycles, wait_cycles, cpu_cycles;
    uint32_t first_error[12];
} SdMetrics;
extern SdMetrics storage_sd;
bool storage_sd_guards(void);
void storage_idle(void);
#endif
