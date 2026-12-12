#include "game_fixture.h"
#include "internal.h"
#include <assert.h>

volatile GameRecord game_record;
static uint8_t elf[FIXTURE_BYTES], image[GAME_IMAGE_BYTES], save[8];
static uint32_t position[3], open_count;
static bool open_file[3], queued, saved, directory, fail_close, fail_read, short_read;

void *game_image_pointer(uint32_t address)
{
    assert(address>=GAME_CODE_BASE && address-GAME_CODE_BASE<sizeof image);
    return image+(address-GAME_CODE_BASE);
}

bool system_game_enqueue(void) { queued=true; return true; }

StorageResult storage_open(StorageHandle *handle,const char *path,StorageMode mode)
{
    unsigned file;
    if (!strcmp(path,"/games/demo/game.elf") && mode==ST_READ) file=1;
    else if (!strcmp(path,"/games/demo/saves/score.bin") && directory) {
        if (mode==ST_CREATE_NEW && !saved) saved=true;
        if (!saved) return ST_NOT_FOUND;
        file=2;
    } else return ST_NOT_FOUND;
    assert(!open_file[file]);
    open_file[file]=true; ++open_count;
    position[file]=0;
    *handle=file;
    return ST_OK;
}
StorageResult storage_close(StorageHandle file)
{
    assert(file<3 && open_file[file]);
    if (fail_close) return ST_IO;
    open_file[file]=false; --open_count;
    return ST_OK;
}
void storage_detach(void)
{
    open_count=0;
    memset(open_file,0,sizeof open_file);
}
StorageResult storage_seek(StorageHandle file,int64_t offset,StorageWhence whence)
{
    assert(file<3 && open_file[file] && whence==ST_SEEK_SET);
    if (offset<0 || (uint64_t)offset>(file==1?sizeof elf:sizeof save)) return ST_RANGE;
    position[file]=(uint32_t)offset;
    return ST_OK;
}
StorageResult storage_size(StorageHandle file,uint32_t *size)
{
    assert(file<3 && open_file[file]);
    *size=file==1?sizeof elf:sizeof save;
    return ST_OK;
}
StorageResult storage_read(StorageHandle file,void *data,size_t size,size_t *done)
{
    assert(file<3 && open_file[file]);
    if (fail_read && file==1 && position[file]>=132) return ST_IO;
    const uint8_t *from=file==1?elf:save;
    size_t available=(file==1?sizeof elf:sizeof save)-position[file];
    *done=size>available?available:size;
    if (short_read && file==1 && position[file]==136) *done=0;
    memcpy(data,from+position[file],*done);
    position[file]+=(uint32_t)*done;
    return ST_OK;
}
StorageResult storage_write(StorageHandle file,const void *data,size_t size,size_t *done)
{
    assert(file==2 && open_file[file]);
    assert(position[file]+size<=sizeof save);
    memcpy(save+position[file],data,size);
    position[file]+=(uint32_t)size;
    *done=size;
    return ST_OK;
}
StorageResult storage_mkdir(const char *path)
{
    assert(!strcmp(path,"/games/demo/saves"));
    if (directory) return ST_EXISTS;
    directory=true;
    return ST_OK;
}
static unsigned rpc(unsigned operation)
{
    assert(game_io_submit(operation) && queued);
    assert(!game_io_ready());
    queued=false;
    game_storage_run(true);
    assert(game_io_ready());
    return game_io.result;
}
static unsigned load(void)
{
    strcpy(game_io.path,"/games/demo");
    strcpy(game_io.name,"game.elf");
    game_io.argument=64;
    return rpc(GAME_IO_LOAD);
}

int main(void)
{
    game_fixture(elf);
    for (unsigned run=0;run<2;++run) {
        memset(image,0x5a,sizeof image);
        assert(load()==ST_OK && game_io.elf_result==GAME_ELF_OK && !open_count);
        assert(game_io.value==GAME_CODE_BASE+5U);
        assert(!memcmp(image+GAME_SEGMENT_BYTES,elf+136,4));
        for (unsigned i=4;i<8;++i) assert(!image[GAME_SEGMENT_BYTES+i]);
        game_io.argument=GAME_SAVE_UPDATE;
        strcpy(game_io.name,"../escape");
        assert(rpc(GAME_IO_OPEN)==ST_PATH && !open_count);
        strcpy(game_io.name,"score.bin");
        assert(rpc(GAME_IO_OPEN)==ST_OK && open_count==1 && game_io.value);
        uint32_t id=game_io.value;
        game_io.handle=id;
        memcpy(game_io.data,"12345678",8);
        game_io.argument=8;
        assert(rpc(GAME_IO_WRITE)==ST_OK && game_io.value==8);
        assert(rpc(GAME_IO_CLEANUP)==ST_OK && !open_count);
        game_io.handle=id;
        assert(rpc(GAME_IO_CLOSE)==ST_INVALID);
    }
    assert(load()==ST_OK);
    game_io.argument=GAME_SAVE_READ;
    strcpy(game_io.name,"score.bin");
    assert(rpc(GAME_IO_OPEN)==ST_OK);
    game_io.handle=game_io.value;
    assert(rpc(GAME_IO_WRITE)==ST_ACCESS);
    fail_close=true;
    assert(rpc(GAME_IO_CLEANUP)==ST_IO && !open_count && game_record.close_errors==1);
    fail_close=false;
    fail_read=true;
    assert(load()==ST_IO && game_io.elf_result==GAME_ELF_IO && !open_count);
    for (unsigned i=0;i<8;++i) assert(!image[i] && !image[GAME_SEGMENT_BYTES+i]);
    fail_read=false;
    short_read=true;
    assert(load()==ST_EOF && game_io.elf_result==GAME_ELF_IO && !open_count);
    game_cancel_load=true;
    assert(load()==ST_OK && game_io.elf_result==GAME_ELF_CANCEL && !open_count);
    assert(game_relative_path("levels/episode1.wad"));
    assert(!game_relative_path("/absolute") && !game_relative_path("a/../b"));
    assert(!game_relative_path("a/.. /b") && !game_relative_path("a//b"));
}
