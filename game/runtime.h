#ifndef CONSOLE_GAME_RUNTIME_H
#define CONSOLE_GAME_RUNTIME_H
#include "xmb.h"
#include "elf.h"

enum { GAME_IDLE,GAME_VALIDATING,GAME_LOADING,GAME_INITIALIZING,GAME_RUNNING,GAME_STOPPING,GAME_CLEANUP };
enum { GAME_LAUNCH_OK, GAME_LAUNCH_ABI, GAME_LAUNCH_BUSY, GAME_LAUNCH_MEMORY };
typedef struct {
    uint32_t magic,version,size,state,launches,returns,error,storage_error,entry,bytes,frames,
        last_frame_us, fps_milli,input_drops,arena_peak,game_log,close_errors;
} GameRecord;
extern volatile GameRecord game_record;
void game_init(void);
bool game_active(void);
unsigned game_start(const XmbGame *game);
void game_input(InputEvent event);
void game_step(void);
#endif
