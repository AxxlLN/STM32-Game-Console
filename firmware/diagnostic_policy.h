#ifndef CONSOLE_DIAGNOSTIC_POLICY_H
#define CONSOLE_DIAGNOSTIC_POLICY_H

#include "storage.h"

enum { CONSOLE_COMBINED_CHUNK=4096, CONSOLE_WRITE_BYTES=4*1024*1024 };
typedef struct { unsigned presses; } WriteConsent;

/* Entry into the warning and confirmation require separate PRESS events. */
static inline bool console_write_confirm(WriteConsent *consent, bool new_press)
{
    if (!new_press || consent->presses!=1) return false;
    consent->presses=0;
    return true;
}

static inline uint32_t console_file_chunk(uint32_t size, uint32_t position, bool combined)
{
    if (position>=size) return 0;
    uint32_t left=size-position;
    uint32_t limit=combined?CONSOLE_COMBINED_CHUNK:STORAGE_BATCH;
    return left<limit?left:limit;
}

#endif
