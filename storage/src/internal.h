#ifndef STORAGE_INTERNAL_H
#define STORAGE_INTERNAL_H
#include "storage.h"
#include "ff.h"

extern StorageCard storage_card;
bool storage_media_ready(void);
StorageResult storage_media_start(void);
void storage_media_stop(void);
void storage_media_scan(bool active);
StorageResult storage_media_error(void);

bool storage_utf8_next(const char **input, uint32_t *code);
bool storage_to_utf16(const char *input, WCHAR output[STORAGE_PATH]);
bool storage_from_utf16(const WCHAR *input, char output[STORAGE_PATH]);
#endif
