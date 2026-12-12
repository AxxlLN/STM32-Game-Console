#include "internal.h"
#include <string.h>

static FATFS fs;
static FILINFO info;
static WCHAR path_a[STORAGE_PATH], path_b[STORAGE_PATH];
static char canonical[STORAGE_PATH];
static bool mounted;
static struct FileSlot { FIL object; uint32_t token; bool writable; } files[4];
static struct DirSlot { DIR object; uint32_t token; } dirs[2];
static uint32_t serial;

static StorageResult result(FRESULT code)
{
    switch (code) {
    case FR_OK: return ST_OK;
    case FR_DISK_ERR: case FR_NOT_READY: {
        StorageResult e = storage_media_error();
        return e == ST_OK ? ST_IO : e;
    }
    case FR_NO_FILE: case FR_NO_PATH: return ST_NOT_FOUND;
    case FR_EXIST: return ST_EXISTS;
    case FR_DENIED: case FR_WRITE_PROTECTED: return ST_ACCESS;
    case FR_INVALID_NAME: return ST_PATH;
    case FR_NO_FILESYSTEM: return ST_FILESYSTEM;
    case FR_TIMEOUT: return ST_TIMEOUT;
    case FR_LOCKED: case FR_TOO_MANY_OPEN_FILES: return ST_BUSY;
    case FR_INVALID_OBJECT: case FR_INVALID_PARAMETER: return ST_INVALID;
    default: return ST_IO;
    }
}

static uint32_t token(unsigned slot)
{
    serial = (serial + 1U) & 0x0fffffffU;
    if (!serial) ++serial;
    return (serial << 4) | slot;
}

bool storage_to_utf16(const char *input, WCHAR output[STORAGE_PATH])
{
    while (*input) {
        uint32_t code;
        if (!storage_utf8_next(&input, &code)) return false;
        if (code > 0xffff) {
            code -= 0x10000U;
            *output++ = (WCHAR)(0xd800U | (code >> 10));
            code = 0xdc00U | (code & 1023U);
        }
        *output++ = (WCHAR)code;
    }
    *output = 0;
    return true;
}

bool storage_from_utf16(const WCHAR *input, char output[STORAGE_PATH])
{
    size_t used = 0;
    while (*input) {
        uint32_t v = *input++;
        if (v >= 0xd800 && v <= 0xdbff) {
            uint32_t low = *input;
            if (low < 0xdc00 || low > 0xdfff) return false;
            ++input;
            v = 0x10000U + ((v - 0xd800U) << 10) + low - 0xdc00U;
        } else if (v >= 0xdc00 && v <= 0xdfff) return false;
        unsigned n = v < 128 ? 1 : v < 2048 ? 2 : v < 65536 ? 3 : 4;
        if (used + n >= STORAGE_PATH) return false;
        static const uint8_t lead[] = {0, 0, 0xc0, 0xe0, 0xf0};
        output[used++] = (char)(lead[n] | (v >> (6U * (n - 1U))));
        for (unsigned i = n - 1U; i; --i) output[used++] = (char)(0x80U | ((v >> (6U * (i - 1U))) & 63U));
    }
    output[used] = 0;
    return true;
}

static StorageResult convert(const char *path, WCHAR *wide)
{
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    StorageResult status = storage_path(path, canonical);
    if (status != ST_OK) return status;
    return storage_to_utf16(canonical, wide) ? ST_OK : ST_PATH;
}

bool storage_get_status(void) { return mounted && storage_media_ready(); }
const StorageCard *storage_get_info(void) { return &storage_card; }

void storage_detach(void)
{
    static const WCHAR root[] = {0};
    f_mount(NULL, root, 0);
    for (unsigned i = 0; i < 4; ++i) files[i].token = 0;
    for (unsigned i = 0; i < 2; ++i) dirs[i].token = 0;
    mounted = false;
    storage_media_stop();
}

void storage_init(void) { storage_detach(); }

StorageResult storage_unmount(void)
{
    for (unsigned i = 0; i < 4; ++i) if (files[i].token) return ST_BUSY;
    for (unsigned i = 0; i < 2; ++i) if (dirs[i].token) return ST_BUSY;
    storage_detach();
    return ST_OK;
}

StorageResult storage_mount(void)
{
    static const WCHAR root[] = {0};
    if (storage_get_status()) return ST_OK;
    storage_detach();
    StorageResult status = storage_media_start();
    if (status != ST_OK) return status;
    FRESULT code = f_mount(&fs, root, 1);
    if (code == FR_OK && fs.fs_type != FS_FAT16 && fs.fs_type != FS_FAT32) return ST_FILESYSTEM;
    mounted = code == FR_OK;
    return result(code);
}

StorageResult storage_volume(StorageVolume *out)
{
    if (!out) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    *out = (StorageVolume){ .type = fs.fs_type == FS_FAT32 ? 32 : 16,
        .clusters = fs.n_fatent - 2, .cluster_bytes = fs.csize * STORAGE_BLOCK };
    out->bytes = (uint64_t)out->clusters * out->cluster_bytes;
    return ST_OK;
}

StorageResult storage_space(StorageVolume *out)
{
    static const WCHAR root[] = {0};
    StorageResult status = storage_volume(out);
    if (status != ST_OK) return status;
    DWORD free;
    FATFS *volume;
    BYTE previous_flags = fs.fsi_flag;
    storage_media_scan(true);
    FRESULT code = f_getfree(root, &free, &volume);
    storage_media_scan(false);
    if (code != FR_OK) {
        /* R0.12c publishes a partial count and marks FSInfo dirty even
           when a sector read fails during the walk. Discard that count. */
        fs.free_clst = UINT32_MAX;
        fs.fsi_flag = previous_flags;
        return result(code);
    }
    if (free > out->clusters) return ST_FILESYSTEM;
    out->free_valid = true;
    out->free_clusters = free;
    out->free_bytes = (uint64_t)free * out->cluster_bytes;
    return ST_OK;
}

static struct FileSlot *file(StorageHandle handle)
{
    unsigned i = handle & 15;
    return handle && i < 4 && files[i].token == handle ? &files[i] : NULL;
}

static struct DirSlot *directory(StorageHandle handle)
{
    unsigned i = handle & 15;
    return handle && i >= 4 && i < 6 && dirs[i - 4].token == handle ? &dirs[i - 4] : NULL;
}

StorageResult storage_open(StorageHandle *handle, const char *path, StorageMode mode)
{
    if (!handle || (unsigned)mode > ST_UPDATE) return ST_INVALID;
    *handle = 0;
    StorageResult s = convert(path, path_a);
    if (s != ST_OK) return s;
    for (unsigned i = 0; i < 4; ++i) if (!files[i].token) {
        BYTE flags = mode == ST_READ ? FA_READ :
            mode == ST_CREATE_NEW ? FA_READ | FA_WRITE | FA_CREATE_NEW : FA_READ | FA_WRITE;
        FRESULT code = f_open(&files[i].object, path_a, flags);
        if (code == FR_OK) {
            files[i].writable = mode != ST_READ;
            *handle = files[i].token = token(i);
        }
        return result(code);
    }
    return ST_BUSY;
}

StorageResult storage_close(StorageHandle handle)
{
    struct FileSlot *f = file(handle);
    if (!f) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    FRESULT code = f_close(&f->object);
    if (code == FR_OK) f->token = 0;
    return result(code);
}

StorageResult storage_read(StorageHandle h, void *data, size_t size, size_t *done)
{
    if (!done) return ST_INVALID;
    *done = 0;
    struct FileSlot *f = file(h);
    if (!f || (!data && size) || size > UINT32_MAX) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    UINT count = 0;
    FRESULT s = size ? f_read(&f->object, data, (UINT)size, &count) : FR_OK;
    *done = count;
    return result(s);
}

StorageResult storage_write(StorageHandle h, const void *data, size_t size, size_t *done)
{
    if (!done) return ST_INVALID;
    *done = 0;
    struct FileSlot *f = file(h);
    if (!f || (!data && size) || size > UINT32_MAX) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    if (!f->writable) return ST_ACCESS;
    if (size > UINT32_MAX - f_tell(&f->object)) return ST_RANGE;
    UINT count = 0;
    FRESULT s = size ? f_write(&f->object, data, (UINT)size, &count) : FR_OK;
    *done = count;
    return s == FR_OK && count < size ? ST_NO_SPACE : result(s);
}

StorageResult storage_seek(StorageHandle h, int64_t offset, StorageWhence whence)
{
    struct FileSlot *f = file(h);
    if (!f || (unsigned)whence > ST_SEEK_END) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    int64_t base = whence == ST_SEEK_CUR ? f_tell(&f->object) : whence == ST_SEEK_END ? f_size(&f->object) : 0;
    if (offset < -base || offset > (int64_t)f_size(&f->object) - base) return ST_RANGE;
    return result(f_lseek(&f->object, (FSIZE_t)(base + offset)));
}

StorageResult storage_tell(StorageHandle h, uint32_t *value)
{
    struct FileSlot *f = file(h);
    if (!f || !value) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    *value = f_tell(&f->object);
    return ST_OK;
}

StorageResult storage_size(StorageHandle h, uint32_t *value)
{
    struct FileSlot *f = file(h);
    if (!f || !value) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    *value = f_size(&f->object);
    return ST_OK;
}

StorageResult storage_sync(StorageHandle h)
{
    struct FileSlot *f = file(h);
    if (!f) return ST_INVALID;
    return storage_get_status() ? result(f_sync(&f->object)) : ST_NOT_MOUNTED;
}

StorageResult storage_directory_open(StorageHandle *handle, const char *path)
{
    if (!handle) return ST_INVALID;
    *handle = 0;
    StorageResult s = convert(path, path_a);
    if (s != ST_OK) return s;
    for (unsigned i = 0; i < 2; ++i) if (!dirs[i].token) {
        FRESULT code = f_opendir(&dirs[i].object, path_a);
        if (code == FR_OK) *handle = dirs[i].token = token(i + 4);
        return result(code);
    }
    return ST_BUSY;
}

static StorageResult entry_from_info(StorageEntry *entry)
{
    entry->size = info.fsize;
    entry->directory = (info.fattrib & AM_DIR) != 0;
    return storage_from_utf16(info.fname, entry->name) ? ST_OK : ST_NAME_LONG;
}

StorageResult storage_directory_next(StorageHandle h, StorageEntry *entry)
{
    struct DirSlot *d = directory(h);
    if (!d || !entry) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    FRESULT code = f_readdir(&d->object, &info);
    return code != FR_OK ? result(code) : !info.fname[0] ? ST_EOF : entry_from_info(entry);
}

StorageResult storage_directory_close(StorageHandle h)
{
    struct DirSlot *d = directory(h);
    if (!d) return ST_INVALID;
    if (!storage_get_status()) return ST_NOT_MOUNTED;
    FRESULT code = f_closedir(&d->object);
    if (code == FR_OK) d->token = 0;
    return result(code);
}

StorageResult storage_stat(const char *path, StorageEntry *entry)
{
    if (!entry) return ST_INVALID;
    StorageResult s = convert(path, path_a);
    if (s != ST_OK) return s;
    if (!path_a[1]) {
        *entry=(StorageEntry){.name="/",.directory=true};
        return ST_OK;
    }
    FRESULT code = f_stat(path_a, &info);
    return code == FR_OK ? entry_from_info(entry) : result(code);
}

StorageResult storage_exists(const char *path, bool *exists)
{
    if (!exists) return ST_INVALID;
    *exists = false;
    StorageResult s = convert(path, path_a);
    if (s != ST_OK) return s;
    if (!path_a[1]) { *exists=true; return ST_OK; }
    FRESULT code = f_stat(path_a, &info);
    *exists = code == FR_OK;
    return code == FR_NO_FILE || code == FR_NO_PATH ? ST_OK : result(code);
}

StorageResult storage_mkdir(const char *path)
{
    StorageResult s = convert(path, path_a);
    return s == ST_OK ? result(f_mkdir(path_a)) : s;
}

StorageResult storage_rename(const char *from, const char *to)
{
    StorageResult s = convert(from, path_a);
    if (s == ST_OK) s = convert(to, path_b);
    return s == ST_OK ? result(f_rename(path_a, path_b)) : s;
}

StorageResult storage_remove(const char *path)
{
    StorageResult s = convert(path, path_a);
    return s == ST_OK ? result(f_unlink(path_a)) : s;
}

const char *storage_error_name(StorageResult error)
{
    static const char *const names[] = {"OK","INVALID","BAD PATH","NAME TOO LONG","NOT MOUNTED",
        "NO CARD RESPONSE","CARD INIT","UNSUPPORTED FS","NOT FOUND","EXISTS","ACCESS","BUSY",
        "NO SPACE","IO","TIMEOUT","CRC","IDMA","EOF","RANGE","INTEGRITY","FILE TOO SMALL"};
    return (unsigned)error < sizeof names / sizeof *names ? names[error] : "UNKNOWN";
}
