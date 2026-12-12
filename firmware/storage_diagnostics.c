#include "storage_diagnostics.h"
#include "diagnostic_policy.h"
#include "platform.h"
#include <string.h>

enum { TMP_ATTEMPTS=32, READ_LIMIT=4*1024*1024 };
static volatile ConsoleDiagnostics *const diag=&console_diagnostics;
static struct { uint32_t before; uint8_t bytes[STORAGE_BATCH]; uint32_t after; } io;
static char path[STORAGE_PATH], selected[STORAGE_PATH], new_path[STORAGE_PATH], temporary[16];
static StorageEntry item;
static StorageHandle file, directory;
static bool item_valid, overlap_spi, overlap_dma2d;
static ConsoleSdJob job;
static uint64_t bytes, measured_cycles;
static uint32_t file_size, position, start_ms, nonce, crc;

void console_sd_init(void)
{
    storage_init();
    io.before=0xabcd1216U;
    io.after=0x1612dcbaU;
    strcpy(path,"/");
}

static StorageResult report(StorageResult result)
{
    diag->storage_result=result;
    diag->mounted=storage_get_status();
    return result;
}

void storage_idle(void)
{
    if (job==CONSOLE_SD_COMBINED) console_observe_overlap(&overlap_spi,&overlap_dma2d);
#ifndef CONSOLE_RTOS
    console_display_poll();
    if (job==CONSOLE_SD_COMBINED) console_combined_render();
#endif
}

static void leave_file(StorageResult result)
{
    ConsoleSdJob previous=job;
    job=CONSOLE_SD_IDLE;
#ifndef CONSOLE_RTOS
    if (previous==CONSOLE_SD_COMBINED) console_combined_end();
#endif
    if (file) {
        if (result!=ST_OK && previous==CONSOLE_SD_WRITE) storage_detach();
        else if (storage_get_status()) {
            StorageResult closed=storage_close(file);
            if (closed!=ST_OK) {
                if (result==ST_OK) result=closed;
                storage_detach();
            }
        } else storage_detach();
        file=0;
    }
    report(result);
}

StorageResult console_sd_mount(void)
{
    if (job!=CONSOLE_SD_IDLE) return ST_BUSY;
    console_browser_close();
    StorageResult result=storage_unmount();
    if (result==ST_OK) result=storage_mount();
    const StorageCard *card=storage_get_info();
    diag->sector_count=card->sectors;
    diag->sd_hz=card->sd_hz;
    diag->sd_width=card->bus_width;
    StorageVolume volume;
    diag->filesystem=storage_volume(&volume)==ST_OK?volume.type:0;
    selected[0]=0;
    strcpy(path,"/");
    return report(result);
}

StorageResult console_sd_scan(StorageVolume *result)
{
    return report(storage_space(result));
}

void console_browser_close(void)
{
    if (directory) {
        if (storage_directory_close(directory)!=ST_OK) storage_detach();
        directory=0;
    }
    item_valid=false;
}

StorageResult console_browser_next(void)
{
    StorageResult result=storage_directory_next(directory,&item);
    item_valid=result==ST_OK;
    return report(result);
}

StorageResult console_browser_open(void)
{
    console_browser_close();
    StorageResult result=storage_directory_open(&directory,path);
    return result==ST_OK?console_browser_next():report(result);
}

StorageResult console_browser_parent(void)
{
    char *end=strrchr(path,'/');
    end[end==path?1:0]=0;
    return console_browser_open();
}

StorageResult console_browser_select(void)
{
    if (!item_valid) return report(ST_NOT_FOUND);
    size_t length=strlen(path), tail=strlen(item.name);
    if (length+tail+1>=sizeof new_path) return report(ST_NAME_LONG);
    memcpy(new_path,path,length);
    if (length>1) new_path[length++]='/';
    memcpy(new_path+length,item.name,tail+1);
    if (item.directory) {
        strcpy(path,new_path);
        return console_browser_open();
    }
    strcpy(selected,new_path);
    return report(ST_OK);
}

const StorageEntry *console_browser_entry(void) { return item_valid?&item:NULL; }
const char *console_browser_path(void) { return path; }
const char *console_selected_path(void) { return selected; }
ConsoleSdJob console_sd_job(void) { return job; }

StorageResult console_sd_begin_read(bool combined)
{
    if (job!=CONSOLE_SD_IDLE) return ST_BUSY;
    if (!*selected) return report(ST_NOT_FOUND);
    StorageResult result=storage_open(&file,selected,ST_READ);
    if (result==ST_OK) result=storage_size(file,&file_size);
    if (result==ST_OK && file_size<(combined?READ_LIMIT:1U)) result=ST_FILE_TOO_SMALL;
    if (result!=ST_OK) { leave_file(result); return result; }
    bytes=measured_cycles=0;
    position=0;
    start_ms=console_ms();
    if (combined) {
        diag->combined_bps=diag->combined_ms=diag->combined_reads=diag->overlap_checks=0;
        diag->overlap_spi_reads=diag->overlap_dma2d_reads=0;
#ifndef CONSOLE_RTOS
        console_combined_begin();
#endif
        job=CONSOLE_SD_COMBINED;
    } else {
        diag->read_bps=0;
        job=CONSOLE_SD_READ;
    }
    return report(ST_OK);
}

StorageResult console_sd_begin_write(void)
{
    if (job!=CONSOLE_SD_IDLE) return ST_BUSY;
    if (!nonce) nonce=console_cycles();
    StorageResult result=ST_EXISTS;
    for (unsigned i=0;i<TMP_ATTEMPTS && result==ST_EXISTS;++i) {
        storage_temp_name(temporary,++nonce);
        result=storage_open(&file,temporary,ST_CREATE_NEW);
    }
    if (result!=ST_OK) return report(result);
    for (unsigned i=0;i<sizeof temporary;++i) diag->temporary[i]=temporary[i];
    position=crc=0;
    measured_cycles=0;
    diag->write_bps=diag->write_verified=diag->expected_crc=diag->actual_crc=0;
    job=CONSOLE_SD_WRITE;
    return report(ST_OK);
}

void console_sd_stop(void)
{
    if (job==CONSOLE_SD_COMBINED || job==CONSOLE_SD_READ) leave_file(ST_OK);
}

static bool read_step(void)
{
    const bool combined=job==CONSOLE_SD_COMBINED;
    uint32_t n=console_file_chunk(file_size,position,combined);
    if (!n) {
        if (!combined) { leave_file(ST_OK); return true; }
        const StorageResult result=storage_seek(file,0,ST_SEEK_SET);
        if (result!=ST_OK) { leave_file(result); return true; }
        position=0;
        n=console_file_chunk(file_size,0,true);
    }
    overlap_spi=overlap_dma2d=false;
    size_t count=0;
    uint32_t begin=console_cycles();
    StorageResult result=storage_read(file,io.bytes,n,&count);
    measured_cycles+=console_cycles()-begin;
    if (result!=ST_OK || count!=n) { leave_file(result==ST_OK?ST_EOF:result); return true; }
    bytes+=count;
    if (!combined) {
        if (measured_cycles) diag->read_bps=(uint32_t)(bytes*CONSOLE_CPU_HZ/measured_cycles);
        if (bytes>=READ_LIMIT || position+n==file_size) { leave_file(ST_OK); return true; }
    } else {
        diag->overlap_spi_reads+=overlap_spi;
        diag->overlap_dma2d_reads+=overlap_dma2d;
        if (diag->combined_reads++<2) {
            const uint32_t expected=storage_crc32(0,io.bytes,n);
            result=storage_seek(file,position,ST_SEEK_SET);
            if (result==ST_OK) result=storage_read(file,io.bytes,n,&count);
            if (result!=ST_OK || count!=n || storage_crc32(0,io.bytes,n)!=expected) {
                leave_file(result==ST_OK?ST_INTEGRITY:result);
                return true;
            }
            ++diag->overlap_checks;
        }
        uint32_t elapsed=console_ms()-start_ms;
        if (elapsed) {
            diag->combined_ms=elapsed;
            diag->combined_bps=(uint32_t)(bytes*1000U/elapsed);
        }
    }
    position+=n;
    return false;
}

static bool write_step(void)
{
    for (unsigned i=0;i<sizeof io.bytes;++i) io.bytes[i]=storage_pattern(position+i);
    uint32_t begin=console_cycles();
    size_t count=0;
    StorageResult result=storage_write(file,io.bytes,sizeof io.bytes,&count);
    measured_cycles+=console_cycles()-begin;
    if (result!=ST_OK || count!=sizeof io.bytes) { leave_file(result==ST_OK?ST_NO_SPACE:result); return true; }
    crc=storage_crc32(crc,io.bytes,count);
    position+=(uint32_t)count;
    if (position!=CONSOLE_WRITE_BYTES) return false;

    begin=console_cycles();
    result=storage_sync(file);
    if (result==ST_OK) result=storage_close(file);
    measured_cycles+=console_cycles()-begin;
    if (result!=ST_OK) { leave_file(result); return true; }
    file=0;
    if (measured_cycles) diag->write_bps=(uint32_t)((uint64_t)position*CONSOLE_CPU_HZ/measured_cycles);
    diag->expected_crc=crc;
    job=CONSOLE_SD_VERIFY;
    result=storage_open(&file,temporary,ST_READ);
    if (result==ST_OK) result=storage_size(file,&file_size);
    if (result!=ST_OK || file_size!=CONSOLE_WRITE_BYTES) {
        leave_file(result==ST_OK?ST_INTEGRITY:result);
        return true;
    }
    position=crc=0;
    return false;
}

static bool verify_step(void)
{
    size_t count=0;
    StorageResult result=storage_read(file,io.bytes,sizeof io.bytes,&count);
    if (result!=ST_OK || count!=sizeof io.bytes) { leave_file(result==ST_OK?ST_INTEGRITY:result); return true; }
    for (unsigned i=0;i<count;++i) if (io.bytes[i]!=storage_pattern(position+i)) {
        leave_file(ST_INTEGRITY);
        return true;
    }
    crc=storage_crc32(crc,io.bytes,count);
    position+=(uint32_t)count;
    if (position!=CONSOLE_WRITE_BYTES) return false;
    diag->actual_crc=crc;
    diag->write_verified=crc==diag->expected_crc;
    leave_file(diag->write_verified?ST_OK:ST_INTEGRITY);
    return true;
}

bool console_sd_step(void)
{
    if (io.before!=0xabcd1216U || io.after!=0x1612dcbaU) console_fault(0x2020);
    switch (job) {
    case CONSOLE_SD_READ: case CONSOLE_SD_COMBINED: return read_step();
    case CONSOLE_SD_WRITE: return write_step();
    case CONSOLE_SD_VERIFY: return verify_step();
    default: return false;
    }
}
