#ifndef CONSOLE_XMB_STORAGE_H
#define CONSOLE_XMB_STORAGE_H
#include "media.h"
#include "preferences.h"

typedef struct {
    XmbStorageResult status;
    union { XmbCatalog catalog; XmbDirectory directory; XmbGame game; XmbPhotoStrip photo; XmbPreferences prefs; };
} XmbStorageReply;

bool system_xmb_submit(const XmbStorageRequest *request);
bool system_xmb_take(XmbStorageResult *result, XmbCatalog *catalog, XmbDirectory *directory,
                     XmbGame *game, XmbPhotoStrip *photo, XmbPreferences *prefs);
void xmb_storage_execute(const XmbStorageRequest *request, XmbStorageReply *reply,
                         void (*yield)(void));
#endif
