#ifndef CONSOLE_XMB_APP_H
#define CONSOLE_XMB_APP_H
#include "system_core.h"
#include "graphics.h"

bool xmb_app_active(void);
void *xmb_app_release_wallpaper(size_t *bytes);
void xmb_app_resume_wallpaper(void);
void xmb_app_return(void);
void xmb_app_game_done(unsigned error,StorageResult storage);
void xmb_app_event(InputEvent event);
bool xmb_app_filter_event(InputEvent *event);
void xmb_app_overlay(GfxSurface *surface);
bool xmb_app_overlay_dirty(void);
void xmb_app_storage(const SystemStorageView *view);
void xmb_app_step(void);
void xmb_app_draw(void);
#endif
