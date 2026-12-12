#include "../firmware/diagnostic_policy.h"
#include "../firmware/platform.h"
#include "../firmware/storage_diagnostics.h"
#include "../storage/src/sdmmc.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static uint8_t medium[CONSOLE_WRITE_BYTES];
static const StorageCard card={.sd_hz=20000000,.bus_width=4,.sectors=125173760};
static bool mounted, temp_exists, writing, combined;
static uint32_t position, clock, opens, writes, syncs, max_read;
volatile ConsoleDiagnostics console_diagnostics;

uint32_t console_cycles(void) { return clock*480000U; }
uint32_t console_ms(void) { return clock; }
void console_fault(unsigned code) { (void)code; abort(); }
void console_display_poll(void) {}
void console_combined_begin(void) { combined=true; }
void console_combined_end(void) { combined=false; }
void console_combined_render(void) {}
void console_observe_overlap(bool *spi,bool *dma2d) { *spi=*dma2d=true; }

void storage_init(void) { mounted=false; }
StorageResult storage_mount(void) { mounted=true; return ST_OK; }
StorageResult storage_unmount(void) { mounted=false; return ST_OK; }
void storage_detach(void) { mounted=false; }
bool storage_get_status(void) { return mounted; }
const StorageCard *storage_get_info(void) { return &card; }
StorageResult storage_volume(StorageVolume *volume) { *volume=(StorageVolume){.type=32}; return ST_OK; }
StorageResult storage_space(StorageVolume *volume) { return storage_volume(volume); }
StorageResult storage_directory_open(StorageHandle *h,const char *path) { assert(!strcmp(path,"/")); *h=5; return ST_OK; }
StorageResult storage_directory_next(StorageHandle h,StorageEntry *e)
{
    assert(h==5); *e=(StorageEntry){.name="demo.bin",.size=sizeof medium}; return ST_OK;
}
StorageResult storage_directory_close(StorageHandle h) { assert(h==5); return ST_OK; }
StorageResult storage_open(StorageHandle *h,const char *path,StorageMode mode)
{
    if (mode==ST_CREATE_NEW) {
        if (!opens++) return ST_EXISTS; /* Must retry under a different name. */
        assert(!temp_exists && !strcmp(path,"/SD160002.TMP"));
        temp_exists=true;
        writing=true;
    } else {
        assert(mode==ST_READ && (!strcmp(path,"/demo.bin") || temp_exists));
        writing=false;
    }
    *h=1; position=0; return ST_OK;
}
StorageResult storage_close(StorageHandle h) { assert(h==1); return ST_OK; }
StorageResult storage_size(StorageHandle h,uint32_t *size) { assert(h==1); *size=sizeof medium; return ST_OK; }
StorageResult storage_seek(StorageHandle h,int64_t offset,StorageWhence whence)
{
    assert(h==1 && offset>=0 && (uint64_t)offset<=sizeof medium && whence==ST_SEEK_SET);
    position=(uint32_t)offset; return ST_OK;
}
StorageResult storage_read(StorageHandle h,void *out,size_t size,size_t *count)
{
    assert(h==1 && !writing && size<=sizeof medium-position);
    if (combined) assert(size<=CONSOLE_COMBINED_CHUNK);
    if (size>max_read) max_read=(uint32_t)size;
    memcpy(out,medium+position,size);
    position+=(uint32_t)size;
    *count=size;
    ++clock;
    storage_idle();
    return ST_OK;
}
StorageResult storage_write(StorageHandle h,const void *data,size_t size,size_t *count)
{
    assert(h==1 && writing && size<=sizeof medium-position);
    memcpy(medium+position,data,size);
    position+=(uint32_t)size;
    *count=size;
    ++writes; ++clock;
    return ST_OK;
}
StorageResult storage_sync(StorageHandle h) { assert(h==1 && writing); ++syncs; ++clock; return ST_OK; }

int main(void)
{
    WriteConsent consent={0};
    assert(!console_write_confirm(&consent,true));
    consent.presses=1;
    assert(!console_write_confirm(&consent,false));
    assert(console_write_confirm(&consent,true));
    assert(!console_write_confirm(&consent,true));
    assert(console_file_chunk(10,11,false)==0);
    assert(console_file_chunk(4097,4096,true)==1);

    console_sd_init();
    assert(console_sd_mount()==ST_OK && console_diagnostics.mounted && !writes);
    assert(console_browser_open()==ST_OK && console_browser_select()==ST_OK);
    console_browser_close();
    assert(console_sd_begin_read(true)==ST_OK);
    for (unsigned i=0;i<3;++i) assert(!console_sd_step());
    console_sd_stop();
    assert(!combined && !writes && max_read==4096 && console_diagnostics.overlap_checks==2);
    assert(console_diagnostics.overlap_spi_reads==3 && console_diagnostics.overlap_dma2d_reads==3);
    max_read=0;
    assert(console_sd_begin_read(false)==ST_OK);
    while (console_sd_job()!=CONSOLE_SD_IDLE) console_sd_step();
    assert(!writes && max_read==STORAGE_BATCH);

    /* The timestamp seeds names. A controlled wrap makes the expected candidate deterministic. */
    clock=0;
    assert(console_sd_begin_write()==ST_OK);
    while (console_sd_job()!=CONSOLE_SD_IDLE) console_sd_step();
    assert(writes==CONSOLE_WRITE_BYTES/STORAGE_BATCH && syncs==1);
    assert(console_diagnostics.write_verified && console_diagnostics.expected_crc==0x980733eeU);
    assert(console_diagnostics.expected_crc==console_diagnostics.actual_crc);
}
