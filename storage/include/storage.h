#ifndef CONSOLE_STORAGE_H
#define CONSOLE_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { STORAGE_PATH = 512, STORAGE_BLOCK = 512, STORAGE_BATCH = 16384 };
typedef uint32_t StorageHandle;
typedef enum {
    ST_OK, ST_INVALID, ST_PATH, ST_NAME_LONG, ST_NOT_MOUNTED, ST_NO_RESPONSE,
    ST_CARD, ST_FILESYSTEM, ST_NOT_FOUND, ST_EXISTS, ST_ACCESS, ST_BUSY,
    ST_NO_SPACE, ST_IO, ST_TIMEOUT, ST_CRC, ST_IDMA, ST_EOF, ST_RANGE, ST_INTEGRITY, ST_FILE_TOO_SMALL
} StorageResult;
typedef enum { ST_READ, ST_CREATE_NEW, ST_UPDATE } StorageMode;
typedef enum { ST_SEEK_SET, ST_SEEK_CUR, ST_SEEK_END } StorageWhence;

typedef struct {
    uint32_t kernel_hz, init_hz, sd_hz, type, sectors, sector_size, bus_width;
    uint32_t cid[4], csd[4], manufacturer, card_state;
    char product[6];
} StorageCard;

typedef struct {
    uint32_t type, clusters, free_clusters, cluster_bytes;
    uint64_t bytes, free_bytes;
    bool free_valid;
} StorageVolume;

typedef struct { char name[STORAGE_PATH]; uint32_t size; bool directory; } StorageEntry;

void storage_init(void);
StorageResult storage_mount(void);
StorageResult storage_unmount(void);
void storage_detach(void);
bool storage_get_status(void);
const StorageCard *storage_get_info(void);
StorageResult storage_volume(StorageVolume *volume);
StorageResult storage_space(StorageVolume *volume);
StorageResult storage_path(const char *input, char output[STORAGE_PATH]);
StorageResult storage_open(StorageHandle *handle, const char *path, StorageMode mode);
StorageResult storage_close(StorageHandle handle);
StorageResult storage_read(StorageHandle handle, void *buffer, size_t size, size_t *done);
StorageResult storage_write(StorageHandle handle, const void *buffer, size_t size, size_t *done);
StorageResult storage_seek(StorageHandle handle, int64_t offset, StorageWhence whence);
StorageResult storage_tell(StorageHandle handle, uint32_t *position);
StorageResult storage_size(StorageHandle handle, uint32_t *size);
StorageResult storage_sync(StorageHandle handle);
StorageResult storage_directory_open(StorageHandle *handle, const char *path);
StorageResult storage_directory_next(StorageHandle handle, StorageEntry *entry);
StorageResult storage_directory_close(StorageHandle handle);
StorageResult storage_stat(const char *path, StorageEntry *entry);
StorageResult storage_exists(const char *path, bool *exists);
StorageResult storage_mkdir(const char *path);
StorageResult storage_rename(const char *from, const char *to);
StorageResult storage_remove(const char *path);
uint32_t storage_crc32(uint32_t previous, const void *data, size_t size);
uint8_t storage_pattern(uint32_t offset);
void storage_temp_name(char name[16], uint32_t nonce);
const char *storage_error_name(StorageResult result);
#endif
