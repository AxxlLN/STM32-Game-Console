#ifndef CONSOLE_GAME_SDK_H
#define CONSOLE_GAME_SDK_H
#include <stdint.h>

#define GAME_SDK_VERSION 1U
enum { GAME_WIDTH=320, GAME_HEIGHT=240, GAME_RGB565=1, GAME_IO_MAX=1024 };
enum { GAME_INIT, GAME_FRAME, GAME_STOP };
enum { GAME_UP, GAME_DOWN, GAME_LEFT, GAME_RIGHT, GAME_A, GAME_B, GAME_START, GAME_SELECT, GAME_L, GAME_R };
enum { GAME_PRESS, GAME_RELEASE };
enum { GAME_ERR_ARGUMENT=-1, GAME_ERR_NOT_FOUND=-2, GAME_ERR_BUSY=-3,
       GAME_ERR_RANGE=-4, GAME_ERR_IO=-5, GAME_ERR_NO_MEDIA=-6, GAME_ERR_ACCESS=-7 };
enum { GAME_RESOURCE, GAME_SAVE_READ, GAME_SAVE_UPDATE };
enum { GAME_CAP_GRAPHICS=1, GAME_CAP_INPUT=2, GAME_CAP_STORAGE=4, GAME_CAP_AUDIO=8 };

typedef struct { uint32_t button,type,time_ms; } GameEvent;

typedef struct {
    uint32_t version,size,capabilities,width,height,pixel_format;
    /* FRAME owns a temporary render target. RGB565 arguments are native 16-bit values. */
    void (*clear)(uint16_t color);
    void (*rect)(int32_t x,int32_t y,int32_t width,int32_t height,uint16_t color);
    int32_t (*bitmap)(int32_t x,int32_t y,uint32_t width,uint32_t height,const uint16_t *pixels);
    void (*text)(int32_t x,int32_t y,const char *text,uint16_t color);
    int32_t (*present)(void);
    uint32_t (*buttons)(void);
    int32_t (*event)(GameEvent *event);
    /* Success: positive handle or zero status, read/write byte count, negative on error. */
    int32_t (*open)(const char *relative,uint32_t mode);
    int32_t (*read)(uint32_t file,void *buffer,uint32_t size);
    int32_t (*write)(uint32_t file,const void *buffer,uint32_t size);
    int32_t (*seek)(uint32_t file,uint32_t offset);
    int32_t (*size_file)(uint32_t file,uint32_t *size);
    int32_t (*close)(uint32_t file);
    uint32_t (*millis)(void);
    void (*delay)(uint32_t milliseconds);
    void *(*alloc)(uint32_t bytes,uint32_t alignment);
    uint32_t (*available)(void);
    void (*reset_arena)(void);
    void (*exit)(void);
    uint32_t (*exit_requested)(void);
    void (*log)(uint32_t diagnostic);
} GameSdk;

/* Return zero on success. INIT and FRAME failures cause cooperative STOP.
   FRAME calls present to submit the leased target when it returns.
   Games run on the GraphicsTask stack and must return from each callback. */
typedef int32_t (*GameEntry)(const GameSdk *sdk,uint32_t phase);
#endif
