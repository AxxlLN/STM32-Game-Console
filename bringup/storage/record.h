#ifndef STAGE16_RECORD_H
#define STAGE16_RECORD_H
#include <stddef.h>
#include <stdint.h>

enum { SD16_MAGIC = 0x53443136, SD16_LANES = 15 };
typedef struct {
    uint32_t size, samples, errors, min_cycles, mean_cycles, max_cycles, p95_cycles, p99_cycles, bytes_per_sec;
    uint32_t single_reads, multi_reads;
} Sd16Rate;
typedef struct {
    uint32_t magic, version, size, stage, status, error, cpu_hz, spi_hz;
    uint32_t kernel_hz, init_hz, sd_hz, card_type, block_size, blocks, bus_width, card_state;
    uint32_t cid[4], csd[4], manufacturer, filesystem, clusters, free_clusters, cluster_bytes;
    uint32_t mount_attempts, mount_failures, reads, writes, crc_errors, timeouts, idma_errors, recoveries;
    uint32_t integrity, expected_crc, actual_crc, storage_guards, frame_integrity, fps_milli, polling_missed;
    uint32_t graphics_errors, dma2d_errors, spi_errors, polling_count, polling_max_cycles, full_frames;
    uint32_t read_bps, write_bps, combined_bps, open_cycles, seek_cycles, benchmark_cpu_ppm, temp_owned;
    uint32_t combined_reads, combined_checked, combined_cpu_ppm, fs_mount_errors;
    uint32_t first_error[12];
    uint64_t capacity, fs_capacity, fs_free, read_bytes, written_bytes, cache_cycles, wait_cycles, cpu_cycles;
    Sd16Rate rate[SD16_LANES];
    char temporary[16], product[8];
    uint32_t seek_count, seek_min, seek_mean, seek_max, sd_errors, scan_status, polling_hz_milli, combined_elapsed_ms;
    uint32_t spi_blocks, dma2d_jobs, overlap_spi_reads, overlap_dma2d_reads;
    uint32_t v1_padding;

    uint32_t operation_result, error_stage, error_op, error_offset, error_file_size, error_lane;
    uint32_t read_state, temp_state, scan_timeouts, fps_intervals, read_completed_lanes, free_valid;
} Sd16Record;

enum { SD16_OP_UI, SD16_OP_OPEN, SD16_OP_READ_SEEK, SD16_OP_READ, SD16_OP_COMBINED_SEEK,
       SD16_OP_COMBINED_READ, SD16_OP_WRITE, SD16_OP_SCAN, SD16_OP_MOUNT, SD16_OP_DELETE, SD16_OP_SYSTEM };
enum { SD16_NOT_STARTED, SD16_RUNNING, SD16_COMPLETE, SD16_CANCELLED, SD16_FAILED };
enum { SD16_TEMP_NONE, SD16_TEMP_OWNED, SD16_TEMP_KEPT, SD16_TEMP_REMOVED, SD16_TEMP_UNCERTAIN };

_Static_assert(sizeof(Sd16Record)==0x478 && offsetof(Sd16Record,operation_result)==0x448 && offsetof(Sd16Record,first_error)==244 &&
               offsetof(Sd16Record,capacity)==296 && offsetof(Sd16Record,rate)==360 &&
               offsetof(Sd16Record,temporary)==1020 && offsetof(Sd16Record,seek_count)==1044,
               "Stage 16 dump ABI");
#endif
