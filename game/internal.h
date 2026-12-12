#ifndef CONSOLE_GAME_INTERNAL_H
#define CONSOLE_GAME_INTERNAL_H
#include "runtime.h"
#include "game_sdk.h"

enum { GAME_IO_LOAD, GAME_IO_OPEN, GAME_IO_READ, GAME_IO_WRITE, GAME_IO_SEEK,
       GAME_IO_SIZE, GAME_IO_CLOSE, GAME_IO_CLEANUP };
typedef struct {
    uint32_t operation,handle,argument,result,value,elf_result;
    char path[STORAGE_PATH],name[96];
    uint8_t data[GAME_IO_MAX];
} GameIo;
extern GameIo game_io;
extern volatile bool game_cancel_load;
bool game_io_submit(unsigned op);
bool game_io_ready(void);
void game_storage_run(bool idle);
bool system_game_enqueue(void);
void *game_image_pointer(uint32_t address);
bool game_relative_path(const char *path);
#endif
