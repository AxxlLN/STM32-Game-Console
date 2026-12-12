#ifndef CONSOLE_GAME_ELF_H
#define CONSOLE_GAME_ELF_H
#include <stdbool.h>
#include <stdint.h>

#define GAME_ABI_MAGIC UINT32_C(0x314b4453) /* SDK1 */
#define GAME_CODE_BASE UINT32_C(0x2405d000)
#define GAME_DATA_BASE UINT32_C(0x2406d000)
#define GAME_SEGMENT_BYTES UINT32_C(0x10000)
#define GAME_IMAGE_BYTES (2U*GAME_SEGMENT_BYTES)
#define GAME_ARENA_BYTES UINT32_C(0x30000)
enum { GAME_ELF_OK, GAME_ELF_IO, GAME_ELF_HEADER, GAME_ELF_ABI, GAME_ELF_TABLE,
       GAME_ELF_SEGMENT, GAME_ELF_RANGE, GAME_ELF_OVERLAP, GAME_ELF_ENTRY,
       GAME_ELF_MEMORY, GAME_ELF_CANCEL };
typedef struct { uint32_t offset,address,filesz,memsz; } GameSegment;
typedef struct { uint32_t entry,count; GameSegment segment[2]; } GameImage;
typedef bool (*GameRead)(void *context,uint32_t offset,void *data,uint32_t bytes);
typedef bool (*GameWrite)(void *context,uint32_t address,uint32_t offset,uint32_t bytes);
typedef void (*GameZero)(void *context,uint32_t address,uint32_t bytes);

unsigned game_elf_validate(GameImage *out,GameRead read,void *ctx,uint32_t file_bytes,uint32_t arena_bytes);
unsigned game_elf_load(const GameImage *image,GameWrite write,GameZero zero,void *ctx);
#endif
