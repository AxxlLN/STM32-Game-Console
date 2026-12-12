#ifndef CONSOLE_XMB_RENDER_H
#define CONSOLE_XMB_RENDER_H
#include "xmb.h"
#include "graphics.h"
#include "preferences.h"
#include "battery.h"

typedef struct {
    const XmbCatalog *catalog;
    const XmbGame *game;
    const StorageEntry *media_item;
    XmbPreferences prefs;
    XmbDate clock, draft;
    BatteryReading battery;
    unsigned battery_toast;
    unsigned setting, choice, theme_panel, clock_choice, preview_system;
    bool wallpaper_visible, preview_procedural, wallpaper_wait, wallpaper_picker;
    int clock_field;
    bool clock_valid;
    const XmbDirectory *directory;
    const char *path;
    const char *firmware;
    const uint8_t *icon;
    size_t icon_bytes;
    unsigned cursor, offset, boot_step;
    uint32_t cpu_hz, lcd_hz, sd_hz, filesystem;
    uint64_t free_bytes;
    bool mounted, free_valid, scheduler, loading;
    StorageResult storage_error;
} XmbView;

void xmb_photo_underlay(GfxSurface *surface,uint8_t *memory,bool save);
void xmb_photo_context(GfxSurface *surface,const XmbView *view);
void xmb_photo_chrome(GfxSurface *surface,const XmbView *view);
void xmb_paint(GfxSurface *surface,const XmbState *state,const XmbView *view,uint32_t now);
#endif
