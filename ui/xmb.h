#ifndef CONSOLE_XMB_H
#define CONSOLE_XMB_H

#include "input.h"
#include "storage.h"

enum { XMB_SETTINGS, XMB_PHOTO, XMB_MUSIC, XMB_GAME, XMB_SYSTEM, XMB_CATEGORIES };
enum { XMB_SET_THEME, XMB_SET_LANGUAGE, XMB_SET_CLOCK, XMB_SET_DISPLAY, XMB_SET_DEVELOPER, XMB_SET_RESET, XMB_SET_FILES };
enum { XMB_GAMES=8, XMB_PAGE=7, XMB_LIST_LIMIT=256, XMB_MANIFEST_BYTES=1024 };
typedef enum { XMB_BOOT, XMB_HOME, XMB_INFO, XMB_BROWSER, XMB_GAME_INFO, XMB_DIAGNOSTICS, XMB_MEDIA, XMB_PHOTO_VIEW, XMB_MUSIC_INFO, XMB_SETTINGS_VIEW, XMB_DEVELOPER, XMB_WALL_PREVIEW } XmbScreen;
typedef enum {
    XMB_MESSAGE_NONE, XMB_WAIT, XMB_NO_CARD, XMB_MOUNT_ERROR, XMB_READ_ERROR,
    XMB_EMPTY, XMB_BAD_MANIFEST, XMB_LOADER_UNAVAILABLE, XMB_UNAVAILABLE,
    XMB_CONTEXT, XMB_RESTART_CONFIRM, XMB_LIMIT, XMB_SELECT_GAME, XMB_BAD_IMAGE, XMB_AUDIO_OFF, XMB_RTC_ERROR, XMB_SAVE_ERROR, XMB_WALL_CONTEXT, XMB_LOAD_ERROR, XMB_SAVING_SETTINGS, XMB_GAME_INVALID, XMB_GAME_MEMORY, XMB_GAME_CALLBACK
} XmbMessage;
typedef enum { XMB_NO_ACTION, XMB_BROWSE, XMB_REFRESH, XMB_RESTART, XMB_SCAN_SPACE, XMB_LAUNCH, XMB_OPEN_MEDIA, XMB_OPEN_SETTING, XMB_PREVIEW_WALL } XmbAction;

typedef struct {
    uint32_t started;
    int16_t initial;
    uint16_t duration;
} XmbMotion;

typedef struct {
    XmbScreen screen;
    XmbMessage message;
    uint8_t category, selected[XMB_CATEGORIES], games;
    XmbMotion horizontal, vertical, opening;
    bool exit_requested;
} XmbState;

typedef struct {
    char name[64], version[24], description[192], executable[64], icon[64];
    uint32_t sdk,arena_bytes;
} XmbManifest;

typedef struct {
    char path[STORAGE_PATH];
    XmbManifest manifest;
} XmbGame;

typedef struct {
    XmbGame games[XMB_GAMES];
    unsigned count, rejected;
    bool limited;
} XmbCatalog;

typedef struct {
    StorageEntry entries[XMB_PAGE];
    unsigned count;
    bool more, limited;
} XmbDirectory;

typedef enum { XMB_STORAGE_CATALOG, XMB_STORAGE_DIRECTORY, XMB_STORAGE_MEDIA, XMB_STORAGE_GAME, XMB_STORAGE_PHOTO, XMB_STORAGE_PREF_LOAD, XMB_STORAGE_PREF_SAVE, XMB_STORAGE_WALLPAPER, XMB_STORAGE_WALL_CHECK } XmbStorageOperation;
typedef struct {
    XmbStorageOperation operation;
    unsigned offset;
    char path[STORAGE_PATH];
    char anchor[STORAGE_PATH];
    unsigned category;
    bool reverse;
    uint8_t prefs[8];
} XmbStorageRequest;

typedef struct { XmbStorageOperation operation; StorageResult result; bool persisted; } XmbStorageResult;


void xmb_init(XmbState *x);
void xmb_open(XmbState *x, XmbScreen screen, uint32_t now);
void xmb_dialog(XmbState *x, XmbMessage message, uint32_t now);
int xmb_offset(const XmbMotion *motion, uint32_t now);
XmbAction xmb_move(XmbState *x, InputEvent event, uint16_t stable, uint32_t now);
XmbMessage xmb_launch(const XmbGame *game);
XmbMessage xmb_storage_message(StorageResult result, bool mount);
unsigned xmb_item_count(const XmbState *x);
const char *xmb_item_label(unsigned category, unsigned item);
bool xmb_manifest_parse(XmbManifest *out, const char *bytes, size_t length);
bool xmb_join(char out[STORAGE_PATH], const char *directory, const char *name);
bool xmb_page_more(unsigned offset, unsigned count);
void xmb_ascii(char *out, size_t capacity, const char *input);
bool xmb_bmp_valid(const uint8_t *bytes, size_t count, unsigned *w, unsigned *h,
                   unsigned *offset, unsigned *stride, bool *bottom_up);
#endif
