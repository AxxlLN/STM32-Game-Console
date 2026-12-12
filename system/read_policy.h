#ifndef CONSOLE_READ_POLICY_H
#define CONSOLE_READ_POLICY_H

#include "system_core.h"
#include <string.h>

static inline bool system_read_valid(const SystemReadRequest *request)
{
    return request && request->path[0] && request->bytes && request->bytes<=SYS_STORAGE_BYTES &&
        memchr(request->path,0,sizeof request->path);
}

static inline bool system_read_fits(const SystemReadResult *result,const void *buffer,uint32_t capacity)
{
    return result->bytes<=capacity && (!result->bytes || buffer);
}

#endif
