#include "internal.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

#ifdef CONSOLE_RTOS
#define GAME_RAM __attribute__((section(".rtos_ram.game")))
#else
#define GAME_RAM
#endif
enum { IO_FREE,IO_QUEUED,IO_READY, GAME_FILES=3 };
typedef struct { StorageHandle token; uint32_t id; bool writable; } GameFile;

GAME_RAM GameIo game_io;
static volatile uint32_t io_state;
static uint32_t next_id;
static GAME_RAM char root[STORAGE_PATH], file_path[STORAGE_PATH];
static GAME_RAM GameFile files[GAME_FILES];
volatile bool game_cancel_load;

bool game_io_submit(unsigned op)
{
    if (io_state==IO_QUEUED) return false;
    game_io.operation=op;
    taskENTER_CRITICAL();
    io_state=IO_QUEUED;
    bool queued=system_game_enqueue();
    if (!queued) io_state=IO_FREE;
    taskEXIT_CRITICAL();
    return queued;
}

bool game_io_ready(void)
{
    taskENTER_CRITICAL();
    bool ready=io_state==IO_READY;
    taskEXIT_CRITICAL();
    return ready;
}

typedef struct { StorageHandle file; StorageResult result; } Source;

static bool read_at(void *context,uint32_t offset,void *data,uint32_t count)
{
    Source *src=context;
    if (game_cancel_load) return false;
    src->result=storage_seek(src->file,offset,ST_SEEK_SET);
    if (src->result!=ST_OK) return false;
    size_t got=0;
    src->result=storage_read(src->file,data,count,&got);
    if (src->result==ST_OK && got!=count) src->result=ST_EOF;
    return src->result==ST_OK;
}

static bool load_at(void *context,uint32_t address,uint32_t offset,uint32_t bytes)
{
    while (bytes) {
        uint32_t count=bytes>4096U?4096U:bytes;
        if (!read_at(context,offset,game_image_pointer(address),count)) return false;
        address+=count;
        offset+=count;
        bytes-=count;
        game_record.bytes+=count;
        vTaskDelay(1);
    }
    return true;
}

static void clear_at(void *context,uint32_t address,uint32_t bytes)
{
    (void)context;
    memset(game_image_pointer(address),0,bytes);
}

static StorageResult close_file(StorageHandle file)
{
    StorageResult result=storage_close(file);
    if (result!=ST_OK) {
        ++game_record.close_errors;
        storage_detach();
        memset(files,0,sizeof files);
    }
    return result;
}

static StorageResult load_game(void)
{
    game_io.elf_result=GAME_ELF_IO;
    if (strncmp(game_io.path,"/games/",7) || !game_relative_path(game_io.name) ||
        strchr(game_io.name,'/') || !xmb_join(file_path,game_io.path,game_io.name))
        return ST_PATH;

    strcpy(root,game_io.path);
    Source src={0};
    src.result=storage_open(&src.file,file_path,ST_READ);
    if (src.result!=ST_OK) return src.result;
    uint32_t bytes;
    src.result=storage_size(src.file,&bytes);
    GameImage image;
    if (src.result==ST_OK)
        game_io.elf_result=game_elf_validate(&image,read_at,&src,bytes,game_io.argument);
    if (game_io.elf_result==GAME_ELF_OK && !game_cancel_load) {
        game_record.state=GAME_LOADING;
        game_io.elf_result=game_elf_load(&image,load_at,clear_at,&src);
        if (game_io.elf_result==GAME_ELF_OK) game_io.value=image.entry;
    }
    if (game_cancel_load) game_io.elf_result=GAME_ELF_CANCEL;

    StorageResult close=close_file(src.file);
    return src.result==ST_OK?close:src.result;
}

static GameFile *find_file(uint32_t token)
{
    for (unsigned i=0;token && i<GAME_FILES;++i)
        if (files[i].id==token) return &files[i];
    return NULL;
}

static StorageResult open_game_file(void)
{
    unsigned mode=game_io.argument;
    if (!game_relative_path(game_io.name) || mode>GAME_SAVE_UPDATE || !*root) return ST_PATH;
    unsigned slot=0;
    while (slot<GAME_FILES && files[slot].token) ++slot;
    if (slot==GAME_FILES) return ST_BUSY;
    bool save=mode!=GAME_RESOURCE;
    if (save && strchr(game_io.name,'/')) return ST_PATH;
    if (save) {
        if (!xmb_join(file_path,root,"saves")) return ST_PATH;
        if (mode==GAME_SAVE_UPDATE) {
            StorageResult result=storage_mkdir(file_path);
            if (result!=ST_OK && result!=ST_EXISTS) return result;
        }
        if (!xmb_join(file_path,file_path,game_io.name)) return ST_PATH;
    } else {
        size_t length=strlen(root), name=strlen(game_io.name);
        if (length+1U+name>=sizeof file_path) return ST_PATH;
        memcpy(file_path,root,length);
        file_path[length++]='/';
        memcpy(file_path+length,game_io.name,name+1);
    }

    StorageHandle file;
    StorageResult result=storage_open(&file,file_path,mode==GAME_SAVE_UPDATE?ST_UPDATE:ST_READ);
    if (result==ST_NOT_FOUND && mode==GAME_SAVE_UPDATE)
        result=storage_open(&file,file_path,ST_CREATE_NEW);
    if (result==ST_OK) {
        next_id=next_id>=INT32_MAX?1U:next_id+1U;
        files[slot]=(GameFile){file,next_id,mode==GAME_SAVE_UPDATE};
        game_io.value=next_id;
    }
    return result;
}

static StorageResult run(void)
{
    if (game_io.operation==GAME_IO_CLEANUP) {
        StorageResult result=ST_OK;
        for (unsigned i=0;i<GAME_FILES;++i) {
            if (files[i].token) {
                StorageResult closed=close_file(files[i].token);
                files[i]=(GameFile){0};
                if (closed!=ST_OK) result=closed;
            }
        }
        root[0]=0;
        return result;
    }
    if (game_io.operation==GAME_IO_LOAD) return load_game();
    if (game_io.operation==GAME_IO_OPEN) return open_game_file();

    GameFile *file=find_file(game_io.handle);
    if (!file) return ST_INVALID;
    size_t count=0;
    StorageResult result;
    switch (game_io.operation) {
    case GAME_IO_READ:
        if (game_io.argument>GAME_IO_MAX) return ST_RANGE;
        result=storage_read(file->token,game_io.data,game_io.argument,&count);
        game_io.value=(uint32_t)count;
        return result;
    case GAME_IO_WRITE:
        if (game_io.argument>GAME_IO_MAX) return ST_RANGE;
        if (!file->writable) return ST_ACCESS;
        result=storage_write(file->token,game_io.data,game_io.argument,&count);
        game_io.value=(uint32_t)count;
        return result;
    case GAME_IO_SEEK:
        return storage_seek(file->token,game_io.argument,ST_SEEK_SET);
    case GAME_IO_SIZE:
        return storage_size(file->token,&game_io.value);
    case GAME_IO_CLOSE:
        result=close_file(file->token);
        *file=(GameFile){0};
        return result;
    default:
        return ST_INVALID;
    }
}

void game_storage_run(bool idle)
{
    game_io.value=0;
    game_io.elf_result=GAME_ELF_OK;
    game_io.result=idle||game_io.operation==GAME_IO_CLEANUP?run():ST_BUSY;
    taskENTER_CRITICAL();
    io_state=IO_READY;
    taskEXIT_CRITICAL();
}
