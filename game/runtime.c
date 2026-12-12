#include "internal.h"
#include "../firmware/platform.h"
#include "system_core.h"
#include "xmb_app.h"
#include "stm32h750xx.h"
#include <string.h>

enum { EVENT_CAPACITY=32, CALLBACK_INIT_ERROR=0x100, CALLBACK_FRAME_ERROR, CALLBACK_STOP_ERROR };
__attribute__((section(".game_diag"))) volatile GameRecord game_record;
static __attribute__((section(".rtos_ram.game"))) GameEvent events[EVENT_CAPACITY];
static uint8_t *arena;
static uint32_t arena_used, events_in, events_out, resume_at, last_present;
static uint32_t painted_state, painted_bytes;
static bool exit_requested, lease_present, cleanup_pending, initialized, pace;
static GameEntry entry;
static GfxFrame *target;

_Static_assert(sizeof(GameRecord)==68,"game diagnostic ABI");
_Static_assert((int)GAME_R==(int)BUTTON_R && (int)GAME_RELEASE==(int)BUTTON_RELEASE,"input ABI");

static uint32_t argb(uint16_t color)
{
    unsigned r=color>>11,g=(color>>5)&63U,b=color&31U;
    return 0xff000000U|((r<<3|r>>2)<<16)|((g<<2|g>>4)<<8)|(b<<3|b>>2);
}
static GfxSurface *surface(void)
{
    return target && !lease_present?&target->surface:NULL;
}
static void clear(uint16_t color)
{
    GfxSurface *s=surface();
    if (s) gfx_clear(s,argb(color));
}
static void rect(int32_t x,int32_t y,int32_t width,int32_t height,uint16_t color)
{
    GfxSurface *s=surface();
    if (s) gfx_rect(s,(GfxRect){x,y,width,height},argb(color),true);
}
static int32_t bitmap(int32_t x,int32_t y,uint32_t width,uint32_t height,const uint16_t *pixels)
{
    GfxSurface *s=surface(), source;
    if (!s || !pixels || !width || !height || width>GAME_WIDTH || height>GAME_HEIGHT ||
        !gfx_surface(&source,(void *)pixels,width*height*2U,width*2U,width,height,GFX_RGB565,false))
        return -1;
    return gfx_bitmap(s,x,y,&source,false)==GFX_OK?0:-1;
}
static void text(int32_t x,int32_t y,const char *value,uint16_t color)
{
    GfxSurface *s=surface();
    if (s && value && x>=-512 && x<320 && y>=-8 && y<240) {
        char line[65];
        size_t n=0;
        while (n<sizeof line-1U && value[n]) { line[n]=value[n]; ++n; }
        line[n]=0;
        gfx_text(s,x,y,line,1,argb(color));
    }
}
static int32_t present(void)
{
    if (!surface()) return -1;
    lease_present=true;
    return 0;
}
static uint32_t buttons(void) { return console_input().stable; }
static int32_t event(GameEvent *out)
{
    if (!out || events_out==events_in) return 0;
    *out=events[events_out++%EVENT_CAPACITY];
    return 1;
}

static int32_t sdk_result(StorageResult result)
{
    switch (result) {
    case ST_OK: return 0;
    case ST_PATH: case ST_NAME_LONG: case ST_INVALID: return GAME_ERR_ARGUMENT;
    case ST_NOT_FOUND: return GAME_ERR_NOT_FOUND;
    case ST_BUSY: return GAME_ERR_BUSY;
    case ST_RANGE: return GAME_ERR_RANGE;
    case ST_NOT_MOUNTED: case ST_NO_RESPONSE: return GAME_ERR_NO_MEDIA;
    case ST_ACCESS: return GAME_ERR_ACCESS;
    default: return GAME_ERR_IO;
    }
}

static int32_t rpc(unsigned operation)
{
    if (!game_io_submit(operation)) return GAME_ERR_BUSY;
    /* StorageTask owns the mailbox through its hardware timeout or completion. */
    while (!game_io_ready()) {
        unsigned wake=system_graphics_wait(1);
        console_spi_service((wake&SYS_WAKE_SPI)!=0);
        console_display_poll();
        InputEvent event_to_queue;
        while (system_input_receive(&event_to_queue)) game_input(event_to_queue);
    }
    return sdk_result((StorageResult)game_io.result);
}

static int32_t open_file(const char *name,uint32_t mode)
{
    if (!game_relative_path(name) || mode>GAME_SAVE_UPDATE) return GAME_ERR_ARGUMENT;
    strcpy(game_io.name,name);
    game_io.argument=mode;
    int32_t result=rpc(GAME_IO_OPEN);
    return result<0?result:(int32_t)game_io.value;
}
static int32_t read_file(uint32_t file,void *buffer,uint32_t bytes)
{
    if ((!buffer && bytes) || bytes>GAME_IO_MAX) return GAME_ERR_RANGE;
    game_io.handle=file;
    game_io.argument=bytes;
    int32_t result=rpc(GAME_IO_READ);
    if (result<0) return result;
    if (game_io.value) memcpy(buffer,game_io.data,game_io.value);
    return (int32_t)game_io.value;
}
static int32_t write_file(uint32_t file,const void *buffer,uint32_t bytes)
{
    if ((!buffer && bytes) || bytes>GAME_IO_MAX) return GAME_ERR_RANGE;
    game_io.handle=file;
    game_io.argument=bytes;
    if (bytes) memcpy(game_io.data,buffer,bytes);
    int32_t result=rpc(GAME_IO_WRITE);
    return result<0?result:(int32_t)game_io.value;
}
static int32_t seek_file(uint32_t file,uint32_t offset)
{
    game_io.handle=file;
    game_io.argument=offset;
    return rpc(GAME_IO_SEEK);
}
static int32_t size_file(uint32_t file,uint32_t *bytes)
{
    if (!bytes) return GAME_ERR_ARGUMENT;
    game_io.handle=file;
    int32_t result=rpc(GAME_IO_SIZE);
    if (!result) *bytes=game_io.value;
    return result;
}
static int32_t close_file(uint32_t file)
{
    game_io.handle=file;
    return rpc(GAME_IO_CLOSE);
}
static void delay(uint32_t milliseconds)
{
    if (milliseconds>INT32_MAX) milliseconds=INT32_MAX;
    resume_at=system_ms()+milliseconds;
    pace=milliseconds!=0;
}
static void *alloc(uint32_t bytes,uint32_t align)
{
    if (!arena || !bytes || !align || align>32U || (align&(align-1U))) return NULL;
    uint32_t start=(arena_used+align-1U)&~(align-1U);
    if (start>GAME_ARENA_BYTES || bytes>GAME_ARENA_BYTES-start) return NULL;
    arena_used=start+bytes;
    if (arena_used>game_record.arena_peak) game_record.arena_peak=arena_used;
    memset(arena+start,0,bytes);
    return arena+start;
}
static uint32_t available(void) { return arena?GAME_ARENA_BYTES-arena_used:0; }
static void reset_arena(void) { arena_used=0; }
static void request_exit(void) { exit_requested=true; }
static uint32_t exiting(void) { return exit_requested; }
static void log_value(uint32_t value) { game_record.game_log=value; }

static const GameSdk sdk={
    .version=GAME_SDK_VERSION,.size=sizeof(GameSdk),
    .capabilities=GAME_CAP_GRAPHICS|GAME_CAP_INPUT|GAME_CAP_STORAGE,
    .width=GAME_WIDTH,.height=GAME_HEIGHT,.pixel_format=GAME_RGB565,
    .clear=clear,.rect=rect,.bitmap=bitmap,.text=text,.present=present,.buttons=buttons,.event=event,
    .open=open_file,.read=read_file,.write=write_file,.seek=seek_file,.size_file=size_file,.close=close_file,
    .millis=system_ms,.delay=delay,.alloc=alloc,.available=available,.reset_arena=reset_arena,
    .exit=request_exit,.exit_requested=exiting,.log=log_value
};

void game_init(void)
{
    game_record=(GameRecord){.magic=0x314d4147U,.version=1,.size=sizeof(GameRecord)};
}

bool game_active(void) { return game_record.state!=GAME_IDLE; }

unsigned game_start(const XmbGame *game)
{
    if (!game || game->manifest.sdk!=GAME_SDK_VERSION) return GAME_LAUNCH_ABI;
    if (game->manifest.arena_bytes>GAME_ARENA_BYTES) return GAME_LAUNCH_MEMORY;
    if (game_active() || strlen(game->manifest.executable)>=sizeof game_io.name)
        return GAME_LAUNCH_BUSY;

    size_t bytes;
    arena=xmb_app_release_wallpaper(&bytes);
    if (!arena || bytes<GAME_ARENA_BYTES) { xmb_app_resume_wallpaper(); arena=NULL; return GAME_LAUNCH_MEMORY; }
    game_cancel_load=false;
    exit_requested=false;
    events_in=events_out=arena_used=last_present=0;
    painted_state=painted_bytes=UINT32_MAX;
    initialized=cleanup_pending=pace=false;
    entry=NULL;
    strcpy(game_io.path,game->path);
    strcpy(game_io.name,game->manifest.executable);
    game_io.argument=game->manifest.arena_bytes;

    uint32_t launches=game_record.launches, returns=game_record.returns;
    game_record=(GameRecord){.magic=0x314d4147U,.version=1,.size=sizeof(GameRecord),
        .state=GAME_VALIDATING,.launches=launches+1U,.returns=returns};
    if (game_io_submit(GAME_IO_LOAD)) return GAME_LAUNCH_OK;
    game_record.state=GAME_IDLE;
    game_record.launches=launches;
    xmb_app_resume_wallpaper();
    arena=NULL;
    return GAME_LAUNCH_BUSY;
}

void game_input(InputEvent input)
{
    if (!game_active()) return;
    unsigned both=(1U<<GAME_START)|(1U<<GAME_SELECT);
    if ((buttons()&both)==both) {
        exit_requested=true;
        game_cancel_load=true;
    }
    if (game_record.state!=GAME_RUNNING || input.button>GAME_R ||
        (input.type!=BUTTON_PRESS && input.type!=BUTTON_RELEASE)) return;
    if (events_in-events_out==EVENT_CAPACITY) { ++game_record.input_drops; return; }
    events[events_in++%EVENT_CAPACITY]=(GameEvent){input.button,input.type,input.timestamp};
}

void *game_image_pointer(uint32_t address) { return (void *)(uintptr_t)address; }

static void sync_image(void)
{
    SCB_CleanDCache_by_Addr(game_image_pointer(GAME_CODE_BASE),GAME_SEGMENT_BYTES);
    SCB_CleanDCache_by_Addr(game_image_pointer(GAME_DATA_BASE),GAME_SEGMENT_BYTES);
    __DSB();
    SCB_InvalidateICache();
    __DSB();
    __ISB();
}

static bool display_ready(void) { return !console_display_busy() && !console_render_busy(); }

static void loading_screen(void)
{
    uint32_t state=game_record.state, bytes=game_record.bytes;
    if ((painted_state==state && painted_bytes==bytes) || !display_ready()) return;
    GfxFrame *screen=console_begin_frame();
    if (!screen) return;
    gfx_clear(&screen->surface,0xff07182fU);
    gfx_text(&screen->surface,28,94,state==GAME_VALIDATING?"VALIDATING GAME":"LOADING GAME",2,0xffffffffU);
    gfx_text(&screen->surface,34,140,"START + SELECT: CANCEL",1,0xffb8d1ebU);
    unsigned width=bytes*240U/GAME_IMAGE_BYTES;
    if (width) gfx_rect(&screen->surface,(GfxRect){34,126,(int32_t)width,3},0xff6be0a0U,true);
    painted_state=state;
    painted_bytes=bytes;
    console_present(screen);
}

static void frame(void)
{
    if (!display_ready()) return;
    uint32_t now=system_ms();
    if (pace && (int32_t)(now-resume_at)<0) return;
    pace=false;
    target=console_begin_frame();
    if (!target) return;
    lease_present=false;
    int32_t result=entry(&sdk,GAME_FRAME);
    if (!result && lease_present && !exit_requested) {
        uint32_t timestamp=console_cycles(), cycles=timestamp-last_present;
        if (game_record.frames && cycles) {
            game_record.fps_milli=(uint32_t)(UINT64_C(480000000000)/cycles);
            game_record.last_frame_us=cycles/480U;
        }
        last_present=timestamp;
        console_present(target);
        ++game_record.frames;
    } else console_discard_frame(target);
    target=NULL;
    if (result) { game_record.error=CALLBACK_FRAME_ERROR; exit_requested=true; }
}

void game_step(void)
{
    switch (game_record.state) {
    case GAME_VALIDATING: case GAME_LOADING:
        loading_screen();
        if ((!exit_requested && painted_state==UINT32_MAX) || !game_io_ready()) return;
        game_record.storage_error=game_io.result;
        game_record.error=game_io.elf_result;
        if (game_io.result!=ST_OK || game_io.elf_result!=GAME_ELF_OK || exit_requested) {
            game_record.state=GAME_STOPPING;
            return;
        }
        game_record.entry=game_io.value;
        sync_image();
        entry=(GameEntry)(uintptr_t)game_io.value;
        game_record.state=GAME_INITIALIZING;
        return;
    case GAME_INITIALIZING:
        if (!display_ready()) return;
        if (!exit_requested) {
            initialized=true;
            if (entry(&sdk,GAME_INIT)) { game_record.error=CALLBACK_INIT_ERROR; exit_requested=true; }
        }
        game_record.state=exit_requested?GAME_STOPPING:GAME_RUNNING;
        return;
    case GAME_RUNNING:
        if (!exit_requested) frame();
        if (exit_requested) game_record.state=GAME_STOPPING;
        return;
    case GAME_STOPPING:
        if (!display_ready()) return;
        exit_requested=true;
        if (initialized && entry(&sdk,GAME_STOP) && !game_record.error)
            game_record.error=CALLBACK_STOP_ERROR;
        initialized=false;
        game_record.state=GAME_CLEANUP;
        return;
    case GAME_CLEANUP:
        if (!cleanup_pending) {
            cleanup_pending=game_io_submit(GAME_IO_CLEANUP);
            return;
        }
        if (!game_io_ready()) return;
        if (game_io.result!=ST_OK && game_record.storage_error==ST_OK)
            game_record.storage_error=game_io.result;
        memset(game_image_pointer(GAME_CODE_BASE),0,GAME_SEGMENT_BYTES);
        memset(game_image_pointer(GAME_DATA_BASE),0,GAME_SEGMENT_BYTES);
        sync_image();
        memset(arena,0,game_record.arena_peak);
        arena=NULL;
        entry=NULL;
        game_record.state=GAME_IDLE;
        ++game_record.returns;
        xmb_app_game_done(game_record.error,(StorageResult)game_record.storage_error);
        return;
    default: return;
    }
}
