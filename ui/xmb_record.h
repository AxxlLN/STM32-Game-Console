#ifndef CONSOLE_XMB_RECORD_H
#define CONSOLE_XMB_RECORD_H
#include <stdint.h>

enum { XMB_DIAG_MAGIC=0x31424d58, XMB_DIAG_VERSION=1 };
typedef struct {
    uint32_t magic, version, size, screen;
    uint32_t frames, animated_frames, intervals, integrity;
    uint32_t min_cycles, max_cycles, catalog_count, catalog_rejected;
    uint64_t sum_cycles;
    uint32_t navigation_intervals, reserved;
    uint64_t navigation_sum_cycles;
} XmbRecord;
_Static_assert(sizeof(XmbRecord)==72,"XMB dump ABI");
extern volatile XmbRecord xmb_record;
#endif
