#include "storage.h"
#include <string.h>

bool storage_utf8_next(const char **input, uint32_t *code)
{
    const unsigned char *p = (const unsigned char *)*input;
    unsigned n = 0;
    uint32_t c = *p++;
    if (c >= 0xf0 && c <= 0xf4) { n = 3; c &= 7; }
    else if (c >= 0xe0 && c <= 0xef) { n = 2; c &= 15; }
    else if (c >= 0xc2 && c <= 0xdf) { n = 1; c &= 31; }
    else if (c >= 128) return false;
    const uint32_t minimum[] = {0, 128, 2048, 65536};
    for (unsigned i = 0; i < n; ++i) {
        if ((*p & 0xc0) != 0x80) return false;
        c = (c << 6) | (*p++ & 63);
    }
    if (c < minimum[n] || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return false;
    *code = c;
    *input = (const char *)p;
    return true;
}

StorageResult storage_path(const char *input, char output[STORAGE_PATH])
{
    if (!input || !output || !*input || input == output) return ST_INVALID;
    size_t length = 1;
    output[0] = '/';
    while (*input) {
        if (*input == '/') { ++input; continue; }
        const char *start = input;
        unsigned units = 0;
        while (*input && *input != '/') {
            uint32_t c;
            if (!storage_utf8_next(&input, &c) || c < 32 || c == 127 ||
                (c < 128 && strchr("\\:*?\"<>|", (int)c))) return ST_PATH;
            units += c > 0xffff ? 2U : 1U;
            if (units > 255) return ST_NAME_LONG;
        }
        /* FatFs canonicalizes trailing dots/spaces. Reject aliases here. */
        if (input[-1] == '.' || input[-1] == ' ' || *start == ' ') return ST_PATH;
        size_t count = (size_t)(input - start);
        if (length + count + (length > 1) >= STORAGE_PATH) return ST_NAME_LONG;
        if (length > 1) output[length++] = '/';
        memcpy(output + length, start, count);
        length += count;
    }
    output[length] = 0;
    return ST_OK;
}

uint32_t storage_crc32(uint32_t previous, const void *buffer, size_t size)
{
    const uint8_t *p = buffer;
    uint32_t crc = ~previous;
    while (size--) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1U)));
    }
    return ~crc;
}

uint8_t storage_pattern(uint32_t offset)
{
    uint32_t v = (offset >> 2) + 0x57f21d7bU;
    v ^= v >> 16; v *= 0x7feb352dU; v ^= v >> 15; v *= 0x846ca68bU; v ^= v >> 16;
    return (uint8_t)(v >> ((offset & 3U) * 8U));
}

void storage_temp_name(char name[16], uint32_t nonce)
{
    memcpy(name, "/SD16", 5);
    for (unsigned i = 0; i < 4; ++i)
        name[5 + i] = "0123456789ABCDEF"[(nonce >> (12U - 4U * i)) & 15U];
    memcpy(name + 9, ".TMP", 5);
}
