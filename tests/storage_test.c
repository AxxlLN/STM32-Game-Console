#include "storage.h"
#include "xmb_storage.h"
#include "transfer.h"
#include "../bringup/storage/benchmark.h"
#include "diskio.h"
#include "ff.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *disk;
static uint32_t sectors;
static bool online;
static StorageResult medium_error;
static uint32_t fail_after;
static bool scan_active, corrupt_settings_write;
StorageCard storage_card;
bool storage_media_ready(void) { return online; }
StorageResult storage_media_error(void) { return medium_error; }
StorageResult storage_media_start(void) { online=true; medium_error=ST_OK; return ST_OK; }
void storage_media_stop(void) { online=false; }
void storage_media_scan(bool active) { scan_active=active; }
DSTATUS disk_status(BYTE drive) { return (drive || !online) ? STA_NOINIT : 0; }
DSTATUS disk_initialize(BYTE drive) { return disk_status(drive); }
DRESULT disk_ioctl(BYTE drive, BYTE op, void *arg)
{
    if (disk_status(drive)) return RES_NOTRDY;
    if (op==CTRL_SYNC) return RES_OK;
    if (op==GET_SECTOR_COUNT) { *(DWORD *)arg=sectors; return RES_OK; }
    return RES_PARERR;
}
DRESULT disk_read(BYTE drive, BYTE *data, DWORD sector, UINT count)
{
    if (disk_status(drive) || !storage_sector_span(sector,count,sectors)) return RES_PARERR;
    if (!--fail_after) { medium_error=ST_TIMEOUT; if (!scan_active) online=false; return RES_ERROR; }
    memcpy(data,disk+(size_t)sector*512,(size_t)count*512);
    return RES_OK;
}
DRESULT disk_write(BYTE drive, const BYTE *data, DWORD sector, UINT count)
{
    if (disk_status(drive) || !storage_sector_span(sector,count,sectors)) return RES_PARERR;
    uint8_t *target=disk+(size_t)sector*512;
    memcpy(target,data,(size_t)count*512);
    if (corrupt_settings_write && !memcmp(data,"XMB\2",4)) {
        target[4]^=1;
        corrupt_settings_write=false;
    }
    return RES_OK;
}

static void little(uint8_t *dest,uint32_t v,unsigned bytes)
{
    for (unsigned i=0;i<bytes;++i) { dest[i]=(uint8_t)v; v>>=8; }
}

/* Host-only blank synthetic media. No OS disks or actual microSD involved. */
static void make_fat(unsigned type)
{
    const uint32_t reserved=type==32?32:1;
    const uint32_t fat_sectors=type==32?600:32;
    sectors=type==32?70000:8000;
    disk=calloc(sectors,512);
    assert(disk);
    disk[0]=0xeb; disk[1]=0x58; disk[2]=0x90;
    little(disk+11,512,2);
    disk[13]=1;
    little(disk+14,reserved,2);
    disk[16]=1;
    disk[21]=0xf8;
    if (type==32) {
        little(disk+32,sectors,4); little(disk+36,fat_sectors,4);
        little(disk+44,2,4); little(disk+48,1,2);
        memcpy(disk+82,"FAT32   ",8);
        little(disk+reserved*512,0x0ffffff8,4);
        little(disk+reserved*512+4,0x0fffffff,4);
        little(disk+reserved*512+8,0x0fffffff,4);
    } else {
        little(disk+17,512,2); little(disk+19,sectors,2); little(disk+22,fat_sectors,2);
        memcpy(disk+54,"FAT16   ",8);
        little(disk+reserved*512,0xfffffff8,4);
    }
    little(disk+510,0xaa55,2);
    fail_after=UINT32_MAX;
}

static void paths_and_limits(void)
{
    char buf[STORAGE_PATH], temp[16], long_name[260];
    assert(storage_path("//games///тест.wad/",buf)==ST_OK);
    assert(!strcmp(buf,"/games/тест.wad"));
    assert(storage_path("games/../x",buf)==ST_PATH);
    assert(storage_path("/x./a",buf)==ST_PATH);
    assert(storage_path("/x /a",buf)==ST_PATH);
    assert(storage_path("C:/x",buf)==ST_PATH);
    assert(storage_path("/x\\y",buf)==ST_PATH);
    assert(storage_path("\xc0\x80",buf)==ST_PATH);
    assert(storage_path("\xed\xa0\x80",buf)==ST_PATH);
    assert(storage_path("\xf4\x90\x80\x80",buf)==ST_PATH);
    memset(long_name,'a',259); long_name[259]=0;
    assert(storage_path(long_name,buf)==ST_NAME_LONG);
    assert(storage_crc32(0,"123456789",9)==0xcbf43926U);
    assert(storage_crc32(storage_crc32(0,"1234",4),"56789",5)==0xcbf43926U);
    assert(storage_pattern(0)==storage_pattern(0));
    assert(storage_pattern(0)!=storage_pattern(71612));
    storage_temp_name(temp,0x102345);
    assert(!strcmp(temp,"/SD162345.TMP"));

    assert(storage_dma_span(0x24000020,STORAGE_BATCH));
    assert(!storage_dma_span(0x20000000,512));
    assert(!storage_dma_span(0x24000001,512));
    assert(!storage_dma_span(0x2407ffe0,512));
    assert(!storage_dma_span(0x24000000,0));
    assert(!storage_dma_span(UINTPTR_MAX&~(uintptr_t)31,512));
    assert(storage_batch(129)==32 && storage_batch(1)==1);
    assert(storage_sector_span(UINT32_MAX-2,2,UINT32_MAX));
    assert(!storage_sector_span(UINT32_MAX-2,3,UINT32_MAX));
    assert(storage_elapsed(3,UINT32_MAX-2,6));
    assert(!storage_elapsed(3,UINT32_MAX-2,7));
}

static void disk_ops(unsigned fat)
{
    StorageHandle h=0, dir=0, stale=0;
    StorageEntry entry;
    StorageVolume vol;
    const char *file="/games/Длинное имя.wad";
    StorageResult s;
    bool exists;
    uint8_t source[517], dest[519];
    size_t n;
    uint32_t pos;
    make_fat(fat);
    storage_init();
    assert(storage_open(&h,file,ST_READ)==ST_NOT_MOUNTED);
    assert(storage_mount()==ST_OK);
    assert(storage_space(&vol)==ST_OK && vol.type==fat);
    assert(storage_stat("/",&entry)==ST_OK && entry.directory);
    assert(storage_mkdir("/games")==ST_OK);
    assert(storage_exists(file,&exists)==ST_OK && !exists);
    assert(storage_open(&h,file,ST_CREATE_NEW)==ST_OK);
    stale=h;
    assert(storage_unmount()==ST_BUSY);
    for (unsigned i=0;i<sizeof source;++i) source[i]=storage_pattern(i);
    assert(storage_write(h,source,sizeof source,&n)==ST_OK && n==sizeof source);
    assert(storage_tell(h,&pos)==ST_OK && pos==sizeof source);
    assert(storage_sync(h)==ST_OK && storage_close(h)==ST_OK);
    assert(storage_open(&h,file,ST_CREATE_NEW)==ST_EXISTS);
    assert(storage_open(&h,file,ST_READ)==ST_OK && h!=stale);
    assert(storage_read(stale,dest,1,&n)==ST_INVALID && n==0);
    assert(storage_seek(h,INT64_MIN,ST_SEEK_CUR)==ST_RANGE);
    assert(storage_seek(h,INT64_MAX,ST_SEEK_CUR)==ST_RANGE);
    assert(storage_seek(h,-3,ST_SEEK_END)==ST_OK);
    memset(dest,0xa5,sizeof dest);
    assert(storage_read(h,dest+1,10,&n)==ST_OK && n==3);
    assert(!memcmp(dest+1,source+sizeof source-3,3) && dest[0]==0xa5 && dest[4]==0xa5);
    assert(storage_read(h,dest,1,&n)==ST_OK && n==0);
    assert(storage_write(h,source,3,&n)==ST_ACCESS);
    assert(storage_close(h)==ST_OK);
    assert(storage_directory_open(&dir,"/games")==ST_OK);
    assert(storage_directory_next(dir,&entry)==ST_OK && entry.size==sizeof source);
    assert(!strcmp(entry.name,"Длинное имя.wad") && !entry.directory);
    assert(storage_directory_next(dir,&entry)==ST_EOF && storage_directory_close(dir)==ST_OK);

    char temp[16];
    storage_temp_name(temp,0x1234);
    assert(storage_open(&h,temp,ST_CREATE_NEW)==ST_OK);
    for (unsigned i=0;i<sizeof source;++i) source[i]=storage_pattern(i);
    assert(storage_write(h,source,sizeof source,&n)==ST_OK && n==sizeof source);
    assert(storage_close(h)==ST_OK);
    assert(storage_open(&h,temp,ST_CREATE_NEW)==ST_EXISTS && !h);
    assert(storage_open(&h,temp,ST_READ)==ST_OK);
    assert(storage_read(h,dest+1,sizeof source,&n)==ST_OK && !memcmp(dest+1,source,n));
    assert(storage_remove(temp)==ST_BUSY);
    assert(storage_close(h)==ST_OK && storage_remove(temp)==ST_OK);
    assert(storage_exists(temp,&exists)==ST_OK && !exists);
    assert(storage_stat(file,&entry)==ST_OK && entry.size==sizeof source);

    assert(storage_open(&h,file,ST_READ)==ST_OK);
    fail_after=1;
    assert(storage_read(h,dest,512,&n)==ST_TIMEOUT);
    assert(!storage_get_status());
    storage_detach();
    assert(storage_read(h,dest,512,&n)==ST_INVALID);
    fail_after=UINT32_MAX;
    assert(storage_mount()==ST_OK);
    assert(storage_rename(file,"/games/demo.pak")==ST_OK);
    assert(storage_stat("/games/demo.pak",&entry)==ST_OK);
    if (fat==16) {
        /* Fill the synthetic volume to exercise successful short writes. */
        assert(storage_open(&h,"/fill.dat",ST_CREATE_NEW)==ST_OK);
        uint8_t *big=calloc(1,65536);
        assert(big);
        unsigned attempts=0;
        do { s=storage_write(h,big,65536,&n); } while (s==ST_OK && ++attempts<100);
        assert(s==ST_NO_SPACE && n<65536);
        free(big);
        assert(storage_close(h)==ST_OK);
    }
    assert(storage_unmount()==ST_OK);
    memset(disk,0,512);
    assert(storage_mount()==ST_FILESYSTEM);
    storage_detach();
    free(disk);
}

static void free_space(void)
{
    make_fat(32);
    uint8_t *fsinfo=disk+512;
    little(fsinfo,0x41615252,4);
    little(fsinfo+484,0x61417272,4);
    little(fsinfo+488,0,4); /* Stale, but structurally valid FSInfo. */
    little(fsinfo+492,3,4);
    little(fsinfo+510,0xaa55,2);
    assert(storage_mount()==ST_OK);
    StorageVolume vol;
    assert(storage_volume(&vol)==ST_OK && !vol.free_valid);
    fail_after=4;
    assert(storage_space(&vol)==ST_TIMEOUT && !vol.free_valid && storage_get_status());
    fail_after=UINT32_MAX;
    assert(storage_space(&vol)==ST_OK && vol.free_valid && vol.free_clusters==vol.clusters-1);
    assert(vol.free_bytes==(uint64_t)(vol.clusters-1)*512);
    assert(storage_unmount()==ST_OK);
    memset(disk+32*512,0xff,600*512); /* All clusters allocated. */
    assert(storage_mount()==ST_OK);
    assert(storage_space(&vol)==ST_OK && vol.free_valid && !vol.free_clusters && !vol.free_bytes);
    assert(storage_unmount()==ST_OK);
    free(disk);
}

static void preferences_remount(unsigned fat)
{
    static XmbStorageReply reply;
    XmbStorageRequest request={.operation=XMB_STORAGE_PREF_LOAD};
    make_fat(fat);
    storage_init();
    assert(storage_mount()==ST_OK);
    xmb_storage_execute(&request,&reply,NULL);
    assert(reply.status.result==ST_OK && !reply.status.persisted && !reply.prefs.theme);
    XmbPreferences first={.theme=2,.language=1,.overlay=2,.clock_left=1,.wallpaper_system=3};
    assert(xmb_wallpaper_select(&first,"/pictures/family/Пляж.bmp"));
    request.operation=XMB_STORAGE_PREF_SAVE;
    memcpy(request.prefs,&first,sizeof request.prefs);
    strcpy(request.path,first.wallpaper_path);
    xmb_storage_execute(&request,&reply,NULL);
    assert(reply.status.result==ST_OK);
    assert(storage_unmount()==ST_OK);
    storage_init();
    assert(storage_mount()==ST_OK);
    request.operation=XMB_STORAGE_PREF_LOAD;
    xmb_storage_execute(&request,&reply,NULL);
    assert(reply.status.result==ST_OK && reply.status.persisted && !memcmp(&reply.prefs,&first,sizeof first));

    request.operation=XMB_STORAGE_PREF_SAVE;
    request.prefs[0]=1;
    xmb_storage_execute(&request,&reply,NULL);
    assert(reply.status.result==ST_OK);
    request.prefs[0]=3;
    xmb_storage_execute(&request,&reply,NULL);
    assert(reply.status.result==ST_OK);
    assert(storage_unmount()==ST_OK && storage_mount()==ST_OK);
    request.operation=XMB_STORAGE_PREF_LOAD;
    xmb_storage_execute(&request,&reply,NULL);
    assert(reply.status.result==ST_OK && reply.prefs.theme==3 && reply.prefs.clock_left==1 &&
           !strcmp(reply.prefs.wallpaper_path,first.wallpaper_path));

    request.operation=XMB_STORAGE_PREF_SAVE;
    request.prefs[0]=0;
    corrupt_settings_write=true;
    xmb_storage_execute(&request,&reply,NULL);
    assert(reply.status.result==ST_INTEGRITY && !corrupt_settings_write);
    assert(storage_unmount()==ST_OK && storage_mount()==ST_OK);
    request.operation=XMB_STORAGE_PREF_LOAD;
    xmb_storage_execute(&request,&reply,NULL);
    assert(reply.status.result==ST_OK && reply.status.persisted && reply.prefs.theme==3);
    assert(storage_unmount()==ST_OK);
    free(disk);
}

static void benchmark_offsets(void)
{
    const uint32_t lengths[]={512,513,65536,4U<<20,UINT32_MAX};
    for (unsigned i=0;i<sizeof lengths/sizeof *lengths;++i) {
        uint32_t size=lengths[i];
        for (uint32_t span=512;span<=65536 && span<=size;span*=2) {
            uint32_t pos=0;
            for (unsigned sample=0;sample<24;++sample) {
                uint32_t random=sd16_read_offset(size,span,pos,sample,true);
                assert(random%512==0 && random<=size-span);
                pos=sd16_read_offset(size,span,pos,sample,false);
                assert(pos<=size-span);
                pos+=span;
            }
        }
    }
    assert(sd16_read_offset(513,512,512,1,false)==0);
}

int main(void)
{
    paths_and_limits();
    disk_ops(16);
    disk_ops(32);
    free_space();
    preferences_remount(16);
    preferences_remount(32);
    benchmark_offsets();
}
