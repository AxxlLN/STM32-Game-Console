#ifndef CONSOLE_STORAGE_DIAGNOSTICS_H
#define CONSOLE_STORAGE_DIAGNOSTICS_H
#include "storage.h"

typedef enum { CONSOLE_SD_IDLE, CONSOLE_SD_READ, CONSOLE_SD_WRITE, CONSOLE_SD_VERIFY, CONSOLE_SD_COMBINED } ConsoleSdJob;

void console_sd_init(void);
StorageResult console_sd_mount(void);
StorageResult console_sd_scan(StorageVolume *result);
StorageResult console_browser_open(void);
StorageResult console_browser_next(void);
StorageResult console_browser_parent(void);
StorageResult console_browser_select(void);
void console_browser_close(void);
const StorageEntry *console_browser_entry(void);
const char *console_browser_path(void);
const char *console_selected_path(void);
ConsoleSdJob console_sd_job(void);
StorageResult console_sd_begin_read(bool combined);
StorageResult console_sd_begin_write(void);
void console_sd_stop(void);
bool console_sd_step(void);
#endif
