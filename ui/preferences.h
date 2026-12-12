#ifndef XMB_PREFERENCES_H
#define XMB_PREFERENCES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "storage.h"

enum { XMB_THEME_COUNT=4, XMB_LANG_COUNT=2, XMB_OVERLAY_COUNT=3, XMB_PREF_V1_BYTES=16, XMB_PREF_BYTES=20+STORAGE_PATH };
typedef struct {
    uint8_t theme, language, hour12, overlay, waves_off, clock_left, wallpaper_system, wallpaper_custom;
    char wallpaper_path[STORAGE_PATH];
} XmbPreferences;
_Static_assert(offsetof(XmbPreferences,wallpaper_path)==8,"Preference mailbox header");
typedef struct { uint8_t year, month, day, hour, minute; } XmbDate;
typedef struct { uint16_t pending; bool latched; } XmbChord;
extern const uint32_t xmb_palette[XMB_THEME_COUNT][3];
bool xmb_preferences_valid(const XmbPreferences *value);
void xmb_preferences_pack(uint8_t out[XMB_PREF_BYTES], const XmbPreferences *value, uint32_t sequence);
bool xmb_preferences_unpack(XmbPreferences *out, uint32_t *sequence, const uint8_t *bytes, size_t count);
bool xmb_wallpaper_select(XmbPreferences *value,const char *path);
void xmb_wallpaper_default(XmbPreferences *value);
bool xmb_wallpaper_path_valid(const char *path);
bool xmb_sequence_after(uint32_t a,uint32_t b);
bool xmb_date_valid(XmbDate date);
void xmb_date_change(XmbDate *date,unsigned field,int direction);
void xmb_time_text(char out[10], XmbDate date, bool valid, bool hour12);
void xmb_date_text(char out[11], XmbDate date);
typedef enum { XMB_CLOCK_WAIT_LSE, XMB_CLOCK_OTHER_SOURCE, XMB_CLOCK_UNSET,
               XMB_CLOCK_SYNC, XMB_CLOCK_INVALID, XMB_CLOCK_VALID, XMB_CLOCK_WRITE_FAILED } XmbClockStatus;
XmbClockStatus xmb_clock_status(void);
bool xmb_rtc_decode(XmbDate *date,uint32_t time,uint32_t day,bool hour12);
bool xmb_clock_read(XmbDate *date);
bool xmb_clock_write(XmbDate date);
#endif
