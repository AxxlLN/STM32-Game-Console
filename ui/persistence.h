#ifndef CONSOLE_XMB_PERSISTENCE_H
#define CONSOLE_XMB_PERSISTENCE_H

#include "storage.h"

enum {
    XMB_PREF_DEFAULT, XMB_PREF_LOADING, XMB_PREF_DIRTY, XMB_PREF_SAVING,
    XMB_PREF_SAVED, XMB_PREF_ERROR, XMB_PREF_NO_CARD
};

typedef struct {
    uint32_t revision, sent, retry_at;
    uint8_t attempts;
    bool dirty, saving;
    StorageResult result;
} XmbPersistence;

static inline void xmb_persistence_retry(XmbPersistence *p,uint32_t now)
{
    p->attempts=0;
    p->retry_at=now;
}

static inline void xmb_persistence_edit(XmbPersistence *p,uint32_t now)
{
    ++p->revision;
    p->dirty=true;
    xmb_persistence_retry(p,now);
}

static inline bool xmb_persistence_due(const XmbPersistence *p,uint32_t now)
{
    return p->dirty && !p->saving && p->attempts<3U && now-p->retry_at<0x80000000U;
}

static inline void xmb_persistence_sent(XmbPersistence *p)
{
    p->sent=p->revision;
    p->saving=true;
}

static inline bool xmb_persistence_finish(XmbPersistence *p,StorageResult result,uint32_t now)
{
    p->saving=false;
    p->result=result;
    if (p->sent!=p->revision) return false;
    if (result==ST_OK) p->dirty=false;
    else if (result==ST_BUSY || result==ST_NOT_MOUNTED) p->retry_at=now+100U;
    else if (result==ST_TIMEOUT || result==ST_CRC || result==ST_IO || result==ST_IDMA) {
        ++p->attempts;
        p->retry_at=now+250U;
    } else p->attempts=3U;
    return p->attempts>=3U;
}

#endif
