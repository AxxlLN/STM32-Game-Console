#include "storage/record.h"
#include "storage/benchmark.h"
#include "../storage/src/sdmmc.h"
#include "input_rgb/gpio.h"
#include "graphics_dma2d/transport.h"
#include "graphics_dma2d.h"
#include "display_highspeed/highspeed.h"
#include "performance_clock/performance.h"
#include "platform.h"
#include "input.h"
#include "rgb.h"
#include <stdarg.h>
#include <string.h>

enum { CARD, FILE_SYSTEM, BROWSER, READ_TEST, WRITE_TEST, INTEGRITY, COMBINED, REMOUNT, SYSTEM, MENU_SIZE };
static const char *const labels[]={"CARD INFORMATION","FILE SYSTEM","DIRECTORY BROWSER","READ BENCHMARK",
    "WRITE BENCHMARK","DATA INTEGRITY","COMBINED LOAD","REINITIALIZE / REMOUNT","SYSTEM INFORMATION"};
enum { CPU=480000000, FILE_BYTES=4*1024*1024, SAMPLES=24 };
enum { IDLE, READ, CREATE, WRITE, SYNC, CLOSE_WRITE, REOPEN, VERIFY, DELETE_ASK, COMBINE };

__attribute__((section(".storage_diag"))) volatile Sd16Record bringup_storage_sdmmc;
__attribute__((section(".highspeed_diag"))) volatile HighspeedRecord bringup_display_highspeed;
__attribute__((section(".performance_dma_diag"))) _Alignas(2048) volatile DisplayDmaDiagnostics bringup_display_dma;

static volatile Sd16Record *const r = &bringup_storage_sdmmc;
static struct { _Alignas(32) uint8_t before[32], pixels[DMA_FRAME_BYTES], after[32]; } fb[2];
static struct { uint32_t pre; uint8_t data[STORAGE_BATCH]; uint32_t post; } io;
static GraphicsSpi spi;
static GfxFrames frames;
static GfxTransport transport;
static GfxDma2d dma2d;
static GfxRenderer renderer;
static GfxFrame *rendering;
static GfxFrame *verified_frame;
static uint32_t frame_hash, animation, previous_frame, combined_start, combined_frames;
static uint64_t combined_bytes, combined_cpu, combined_ticks;
static bool overlap_spi, overlap_dma2d, combined_present;
static Input input;
static Rgb rgb;
static volatile uint32_t ticks, last_tick, max_interval, missed, polls;
static uint32_t tick_fraction;
static volatile uint64_t poll_cycles;
static StorageVolume volume;
static StorageHandle file, dir;
static StorageEntry entry;
static char browser[STORAGE_PATH], selected[STORAGE_PATH], temp[16], joined[STORAGE_PATH];
static uint32_t file_size, position, nonce, mode, page=MENU_SIZE, action, confirmation;
static uint32_t write_crc, read_crc, sample_at, lane, samples[FILE_BYTES/STORAGE_BATCH], open_mark;
static uint64_t sample_cycles, lane_bytes, benchmark_read_cycles, benchmark_cpu_cycles;
static uint32_t total_read_peak, lane_single, lane_multi;
static uint64_t seek_total;
static bool dirty=true, owned, browser_eof, detach_needed;
static StorageResult message;
static uint32_t active_stage(void) { return page==MENU_SIZE?0:page+1; }
static const uint32_t ink=0xffe0efffU, bg=0xff0d1929U, accent=0xff74dcbaU;

void storage_sd_irq(void);
static void line(GfxSurface *s, unsigned row, const char *value) { gfx_text(s,8,34+row*16,value,1,ink); }

/* LCD messages use only strings and unsigned integers. */
static void lcd_format(char *out, size_t size, const char *format, ...)
{
    va_list args;
    va_start(args,format);
    char *end=out+size-1;
    while (*format && out<end) {
        if (*format!='%') { *out++=*format++; continue; }
        ++format;
        unsigned width=0;
        bool limit=*format=='.';
        if (limit) ++format;
        while (*format>='0' && *format<='9') width=width*10U+(unsigned)(*format++-'0');
        if (*format=='s') {
            const char *p=va_arg(args,const char *);
            for (unsigned i=0; *p && out<end && (!limit || i<width); ++i) *out++=*p++;
            ++format;
            continue;
        }
        ++format; /* long */
        unsigned base=*format++=='x'?16:10;
        unsigned long v=va_arg(args,unsigned long);
        char digits[16];
        unsigned n=0;
        do { digits[n++]="0123456789ABCDEF"[v%base]; v/=base; } while (v);
        for (unsigned i=n; i<width && out<end; ++i) *out++='0';
        while (n && out<end) *out++=digits[--n];
    }
    *out=0;
    va_end(args);
}

void highspeed_trace_setup(uint32_t a,uint32_t b) { (void)a; (void)b; }
void highspeed_trace_complete(uint32_t a) { (void)a; }
void highspeed_trace_start(uint32_t a) { (void)a; }
void highspeed_trace_close(void) {}
void highspeed_record_stop(unsigned err,unsigned exception)
{
    r->status=3;
    r->error=err;
    r->operation_result=err;
    r->error_stage=active_stage();
    r->error_op=SD16_OP_SYSTEM;
    r->error_offset=r->error_file_size=r->error_lane=0;
    ++r->graphics_errors;
    if (!r->first_error[0]) { r->first_error[0]=err; r->first_error[11]=exception; }
}

static void graphics_check(GfxResult status)
{
    if (status==GFX_OK || status==GFX_PENDING) return;
    r->dma2d_errors=dma2d.errors;
    r->spi_errors=bringup_display_dma.faults;
    performance_stop(0x1600U | (unsigned)status);
}

static void tick_irq(void)
{
    uint32_t now=DWT->CYCCNT, delta=now-last_tick;
    last_tick=now;
    if (polls) {
        poll_cycles+=delta;
        if (delta>max_interval) max_interval=delta;
    }
    uint32_t fraction=tick_fraction+delta%(CPU/1000U);
    uint32_t steps=delta/(CPU/1000U)+fraction/(CPU/1000U);
    tick_fraction=fraction%(CPU/1000U);
    ticks+=steps;
    if (steps>1) missed+=steps-1;
    if (input_update(&input,input_gpio_sample(),ticks)) ++polls;
    rgb_update(&rgb,ticks);
}

static void input_start(void)
{
    input_gpio_init();
    rgb_gpio_init(INPUT_RGB_ACTIVE_LOW);
    input_init(&input,&input_defaults);
    rgb_init(&rgb,rgb_gpio_write,INPUT_RGB_ACTIVE_LOW);
    rgb_set_color(&rgb,0,0,1);
    uint32_t *table=(uint32_t *)SCB->VTOR;
    table[15]=(uintptr_t)tick_irq;
    table[16+SDMMC1_IRQn]=(uintptr_t)storage_sd_irq;
    SCB_CleanDCache_by_Addr(table, (16+SDMMC1_IRQn+1)*sizeof *table);
    __DSB(); __ISB();
    NVIC_SetPriority(SysTick_IRQn,6);
    SCB->ICSR=SCB_ICSR_PENDSTCLR_Msk;
    SysTick->LOAD=CPU/1000U-1;
    SysTick->VAL=0;
    last_tick=DWT->CYCCNT;
    tick_fraction=CPU/2000U;
    SysTick->CTRL=SysTick_CTRL_CLKSOURCE_Msk|SysTick_CTRL_TICKINT_Msk|SysTick_CTRL_ENABLE_Msk;
}

static bool canaries(void)
{
    for (unsigned f=0;f<2;++f)
        for (unsigned i=0;i<32;++i)
            if (fb[f].before[i]!=0x5a || fb[f].after[i]!=0xa5) return false;
    return true;
}

static void complete_graphics(void)
{
    if (frames.transmitting<0) return;
    GfxResult status=gfx_present_poll(&frames,&transport);
    graphics_check(status);
    if (status!=GFX_OK) return;
    if (action==COMBINE && combined_present) {
        uint32_t now=DWT->CYCCNT;
        ++r->full_frames;
        if (previous_frame) {
            combined_ticks+=now-previous_frame;
            ++combined_frames;
        }
        previous_frame=now;
    }
    combined_present=false;
    if (verified_frame) {
        SCB_InvalidateDCache_by_Addr(verified_frame->surface.pixels,DMA_FRAME_BYTES);
        if (high_hash(verified_frame->surface.pixels,DMA_FRAME_BYTES)!=frame_hash) performance_stop(0x1611);
        r->frame_integrity|=1U<<(verified_frame==&frames.frame[1]);
        verified_frame=NULL;
        previous_frame=0;
    }
}

static void present(GfxFrame *f)
{
    graphics_check(gfx_end(&frames,f,&renderer));
    if (action==COMBINE && !(r->frame_integrity&(1U<<(f==&frames.frame[1])))) {
        verified_frame=f;
        frame_hash=high_hash(f->surface.pixels,DMA_FRAME_BYTES);
        previous_frame=0;
    }
    GfxResult result=gfx_present(&frames,&transport);
    graphics_check(result);
    combined_present=action==COMBINE && result==GFX_PENDING;
}

void storage_idle(void)
{
    if (action==COMBINE && (SDMMC1->IDMACTRL & SDMMC_IDMA_IDMAEN) && (SDMMC1->STA & SDMMC_STA_DPSMACT)) {
        overlap_spi |= (SPI1->CR1 & SPI_CR1_CSTART) != 0;
        overlap_dma2d |= (DMA2D->CR & DMA2D_CR_START) != 0;
    }
    complete_graphics();
    if (action!=COMBINE) return;
    if (rendering) {
        GfxResult status=gfx_poll(&renderer);
        graphics_check(status);
        if (status==GFX_OK && frames.transmitting<0) {
            gfx_text(&rendering->surface,8,8,"SDMMC + DMA2D + SPI    B: STOP",1,ink);
            present(rendering);
            rendering=NULL;
        }
        return;
    }
    rendering=gfx_begin(&frames,false);
    if (!rendering) return;
    for (unsigned y=0;y<DMA_LCD_H;++y) {
        high_render_row(gfx_native_pixel(&rendering->surface,0,y),y,HIGH_ANIMATION,animation);
        if ((y&7U)==7U) complete_graphics();
    }
    ++animation;
    GfxSurface native=rendering->surface;
    native.format=GFX_RGB565;
    GfxRect banner={0,0,240,20};
    GfxOp op;
    if (!gfx_prepare(&op,GFX_FILL,&native,banner,NULL,banner,NULL,banner,0xffc70288U))
        performance_stop(0x1612);
    GfxResult started=gfx_submit(&renderer,&op);
    if (started!=GFX_PENDING) performance_stop(0x1613U | (unsigned)started<<8);
}

static void redraw(void)
{
    if (!dirty || action==COMBINE || frames.transmitting>=0 || rendering) return;
    GfxFrame *f=gfx_begin(&frames,false);
    if (!f) return;
    GfxSurface *s=&f->surface;
    char text[72];
    gfx_clear(s,bg);
    gfx_text(s,8,8,page==MENU_SIZE?"STORAGE DIAGNOSTICS":labels[page],2,accent);
    if (page==MENU_SIZE) {
        for (unsigned i=0;i<MENU_SIZE;++i) {
            if (i==mode) gfx_rect(s,(GfxRect){5,32+16*(int)i,310,13},0xff185656U,true);
            line(s,i,labels[i]);
        }
        line(s,10,storage_get_status()?"CARD MOUNTED   UP/DOWN SELECT   A OPEN":"CARD NOT MOUNTED   A OPEN");
    } else if (confirmation) {
        line(s,1,confirmation==1?"A: AUTHORIZE TEMPORARY 4 MIB WRITE":"A AGAIN: CREATE A UNIQUE FILE");
        line(s,2,"B: CANCEL");
    } else if (action==DELETE_ASK) {
        line(s,0,temp);
        line(s,1,"VERIFIED. A: DELETE THIS TEMP FILE");
        line(s,2,"B: KEEP FILE");
    } else if (page==CARD) {
        const StorageCard *c=storage_get_info();
        lcd_format(text,sizeof text,"%s   %s MID %02lx",c->type==1?"SDSC":c->type==2?"SDHC":c->type==3?"SDXC":"NO CARD INFO",
            c->product,(unsigned long)c->manufacturer);
        line(s,0,text);
        lcd_format(text,sizeof text,"%lu MiB   %lu SECTORS",(unsigned long)(c->sectors/2048), (unsigned long)c->sectors);
        line(s,1,text);
        lcd_format(text,sizeof text,"BLOCK %lu  BUS %lu BIT  STATE %lu",(unsigned long)c->sector_size,
            (unsigned long)c->bus_width,(unsigned long)c->card_state);
        line(s,2,text);
        lcd_format(text,sizeof text,"KERNEL %lu kHz  SD %lu kHz",(unsigned long)(c->kernel_hz/1000),(unsigned long)(c->sd_hz/1000));
        line(s,3,text);
        lcd_format(text,sizeof text,"CID %08lx %08lx %08lx %08lx",(unsigned long)c->cid[0],(unsigned long)c->cid[1],
            (unsigned long)c->cid[2],(unsigned long)c->cid[3]);
        line(s,4,text);
        lcd_format(text,sizeof text,"CSD %08lx %08lx %08lx %08lx",(unsigned long)c->csd[0],(unsigned long)c->csd[1],
            (unsigned long)c->csd[2],(unsigned long)c->csd[3]);
        line(s,5,text);
        line(s,7,"A: PROBE IF NEEDED");
    } else if (page==FILE_SYSTEM) {
        lcd_format(text,sizeof text,"FAT%lu  SECTOR %lu",(unsigned long)volume.type,(unsigned long)r->block_size);
        line(s,0,text);
        lcd_format(text,sizeof text,"SIZE %lu MiB   CLUSTER %lu B",(unsigned long)(volume.bytes>>20),
                   (unsigned long)volume.cluster_bytes);
        line(s,1,text);
        if (volume.free_valid) {
            lcd_format(text,sizeof text,"FREE %lu MiB   CLUSTERS %lu",(unsigned long)(volume.free_bytes>>20),
                       (unsigned long)volume.free_clusters);
            line(s,2,text);
        } else line(s,2,"FREE SPACE UNKNOWN");
        line(s,4,r->scan_status==1?"FREE SPACE CHECK COMPLETE":"A: SCAN FREE SPACE");
    } else if (page==BROWSER) {
        lcd_format(text,sizeof text,"AT %.42s",browser); line(s,0,text);
        if (browser_eof) line(s,2,"END OF DIRECTORY");
        else {
            lcd_format(text,sizeof text,"%s %.40s",entry.directory?"DIR":"FILE",entry.name); line(s,2,text);
            lcd_format(text,sizeof text,"%lu bytes",(unsigned long)entry.size); line(s,3,text);
        }
        line(s,5,"DOWN/RIGHT NEXT   UP REWIND   LEFT PARENT");
        line(s,6,"A OPEN DIRECTORY OR SELECT FILE");
    } else if (page==SYSTEM) {
        line(s,0,"CPU 480 MHz  AHB 240 MHz  APB 120 MHz");
        lcd_format(text,sizeof text,"SPI %lu kHz  ICACHE / DCACHE ON",(unsigned long)(r->spi_hz/1000)); line(s,1,text);
        lcd_format(text,sizeof text,"POLLS %lu  MISSED %lu",(unsigned long)polls,(unsigned long)missed); line(s,2,text);
        lcd_format(text,sizeof text,"COMBINED FPS %lu.%03lu  %lu KiB/s",(unsigned long)(r->fps_milli/1000),
            (unsigned long)(r->fps_milli%1000),(unsigned long)(r->combined_bps/1024)); line(s,3,text);
    } else if (page==REMOUNT) {
        line(s,0,"A: UNMOUNT AND PROBE CARD");
        line(s,1,"WRITE / VERIFY MUST BE FINISHED");
    } else {
        lcd_format(text,sizeof text,"FILE %.42s",selected[0]?selected:"(SELECT VIA DIRECTORY BROWSER)"); line(s,0,text);
        lcd_format(text,sizeof text,"POSITION %lu B  TEST %lu",(unsigned long)position,(unsigned long)lane); line(s,1,text);
        lcd_format(text,sizeof text,"MAX READ %lu KiB/s   WRITE %lu KiB/s",(unsigned long)(r->read_bps/1024),
                 (unsigned long)(r->write_bps/1024)); line(s,2,text);
        if (page==WRITE_TEST || page==INTEGRITY) {
            line(s,4,"A: BEGIN TWO-STEP WRITE CONFIRMATION");
            if (owned) line(s,5,temp);
        } else {
            line(s,4,"A: START WITH SELECTED FILE");
            if (!selected[0]) line(s,5,"NO FILE? USE WRITE BENCHMARK TO CREATE ONE");
        }
    }
    if (action>=CREATE && action<=VERIFY) line(s,10,"WRITE / VERIFY ACTIVE. WAIT.");
    else if (page!=MENU_SIZE) line(s,10,"B: BACK / STOP");
    lcd_format(text,sizeof text,"%s",storage_error_name(message));
    gfx_text(s,8,224,text,1,message?0xffffb980U:accent);
    present(f);
    dirty=false;
}

static void report_result(StorageResult code, unsigned op, uint32_t offset, uint32_t size, uint32_t test_lane)
{
    message=code;
    r->operation_result=code;
    if (code!=ST_OK) {
        r->error_stage=active_stage();
        r->error_op=op;
        r->error_offset=offset;
        r->error_file_size=size;
        r->error_lane=test_lane;
        r->error=code;
    }
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    if (code==ST_OK) rgb_set_color(&rgb,0,storage_get_status(),!storage_get_status());
    else (void)rgb_pattern(&rgb,RGB_STATUS,RGB_R,0,1000,180,ticks);
    __set_PRIMASK(mask);
    dirty=true;
}

static void set_error(StorageResult code)
{
    report_result(code,SD16_OP_UI,0,0,0);
}

static void invalidate_space(void)
{
    volume.free_valid=false;
    volume.free_clusters=0;
    volume.free_bytes=0;
    r->scan_status=0;
}

static bool close_browser(void)
{
    StorageResult s=dir?storage_directory_close(dir):ST_OK;
    dir=0;
    if (s!=ST_OK) { set_error(s); return false; }
    return true;
}

static void next_entry(void)
{
    StorageResult s=storage_directory_next(dir,&entry);
    browser_eof=s!=ST_OK;
    set_error(s==ST_EOF?ST_OK:s);
}

static void open_browser(void)
{
    if (!close_browser()) return;
    StorageResult s=storage_directory_open(&dir,browser);
    if (s==ST_OK) next_entry();
    else { browser_eof=true; set_error(s); }
}

static void browser_action(InputButton button)
{
    if (button==BUTTON_RIGHT || button==BUTTON_DOWN) {
        if (!browser_eof && dir) next_entry();
    } else if (button==BUTTON_UP) open_browser();
    else if (button==BUTTON_LEFT) {
        char *end=strrchr(browser,'/');
        if (end) end[end==browser?1:0]=0;
        open_browser();
    } else if (button==BUTTON_A && !browser_eof && dir) {
        unsigned len=strlen(browser), name=strlen(entry.name);
        if (len+1+name>=sizeof joined) { set_error(ST_NAME_LONG); return; }
        memcpy(joined,browser,len);
        if (len>1) joined[len++]='/';
        memcpy(joined+len,entry.name,name+1);
        if (entry.directory) { memcpy(browser,joined,len+name+1); open_browser(); }
        else {
            memcpy(selected,joined,len+name+1);
            close_browser();
            page=MENU_SIZE;
            mode=READ_TEST;
            dirty=true;
        }
    }
}

static void remount(void)
{
    if (owned) { set_error(ST_BUSY); return; }
    close_browser();
    StorageResult s=storage_unmount();
    if (s==ST_OK) s=storage_mount();
    volume=(StorageVolume){0};
    r->scan_status=0;
    selected[0]=0;
    strcpy(browser,"/");
    if (s==ST_OK) (void)storage_volume(&volume);
    if (s==ST_FILESYSTEM) ++r->fs_mount_errors;
    detach_needed=false;
    report_result(s,SD16_OP_MOUNT,0,0,0);
}

static StorageResult open_selected(void)
{
    file_size=0;
    if (!selected[0]) return ST_NOT_FOUND;
    uint32_t start=DWT->CYCCNT;
    StorageResult s=storage_open(&file,selected,ST_READ);
    r->open_cycles=DWT->CYCCNT-start;
    if (s==ST_OK) s=storage_size(file,&file_size);
    if (s==ST_OK && file_size<STORAGE_BLOCK) return ST_FILE_TOO_SMALL;
    return s;
}

static void finish_at(StorageResult status, unsigned op, uint32_t offset)
{
    unsigned finished_action=action;
    if (file) {
        /* On a failed write, close could issue a second write. Discard only
           in-memory handles by detaching, and leave temp file for inspection. */
        if (status!=ST_OK && (action==WRITE || action==SYNC || action==CLOSE_WRITE)) {
            storage_detach();
            owned=false;
            detach_needed=true;
        } else {
            StorageResult close=storage_close(file);
            if (close!=ST_OK) {
                storage_detach();
                owned=false;
                detach_needed=true;
                if (status==ST_OK) status=close;
            }
        }
        file=0;
    }
    if (status!=ST_OK && r->temp_state==SD16_TEMP_OWNED) r->temp_state=SD16_TEMP_UNCERTAIN;
    if (status!=ST_OK) owned=false;
    if (!storage_get_status()) {
        owned=false;
        detach_needed=true;
    }
    if (finished_action==COMBINE) {
        r->fps_intervals=combined_frames;
        if (combined_ticks) r->fps_milli=(uint32_t)((uint64_t)combined_frames*CPU*1000U/combined_ticks);
    }
    if (finished_action==READ)
        r->read_state=status!=ST_OK?SD16_FAILED:lane==14?SD16_COMPLETE:SD16_CANCELLED;
    action=IDLE;
    report_result(status,op,offset,file_size,lane);
}

static void finish(StorageResult status)
{
    finish_at(status,SD16_OP_UI,0);
}

static const uint32_t sizes[]={512,1024,4096,8192,16384,32768,65536};

static void latency(volatile Sd16Rate *dest,uint32_t size,uint64_t bytes,uint64_t cycles,
                    unsigned n,uint32_t *values)
{
    for (unsigned i=1;i<n;++i) {
        uint32_t v=values[i]; unsigned j=i;
        while (j && values[j-1]>v) { values[j]=values[j-1]; --j; }
        values[j]=v;
    }
    dest->size=size; dest->samples=n;
    if (!n) return;
    dest->min_cycles=values[0]; dest->mean_cycles=(uint32_t)(cycles/n);
    dest->max_cycles=values[n-1U];
    dest->p95_cycles=values[(n*95U+99U)/100U-1U];
    dest->p99_cycles=values[(n*99U+99U)/100U-1U];
    dest->bytes_per_sec=cycles?(uint32_t)(bytes*CPU/cycles):0;
}

static StorageResult read_exact(uint32_t len)
{
    while (len) {
        size_t count=0;
        unsigned part=len>sizeof io.data?sizeof io.data:len;
        StorageResult s=storage_read(file,io.data,part,&count);
        if (s!=ST_OK) return s;
        if (count!=part) return ST_EOF;
        len-=part;
    }
    return ST_OK;
}

static void read_step(void)
{
    uint32_t size=sizes[lane%7];
    r->rate[lane].size=size;
    if (file_size<size) { ++lane; dirty=true; }
    else {
        uint32_t offset=sd16_read_offset(file_size,size,sample_at?position:0,sample_at,lane>=7);
        if (lane>=7 || offset!=position || !sample_at) {
            uint32_t start=DWT->CYCCNT;
            StorageResult s=storage_seek(file,offset,ST_SEEK_SET);
            r->seek_cycles=DWT->CYCCNT-start;
            if (!r->seek_count || r->seek_cycles<r->seek_min) r->seek_min=r->seek_cycles;
            if (r->seek_cycles>r->seek_max) r->seek_max=r->seek_cycles;
            seek_total+=r->seek_cycles;
            r->seek_mean=(uint32_t)(seek_total/++r->seek_count);
            if (s!=ST_OK) { ++r->rate[lane].errors; finish_at(s,SD16_OP_READ_SEEK,offset); return; }
            position=offset;
        }
        uint64_t cpu_before=storage_sd.cpu_cycles;
        uint32_t start=DWT->CYCCNT;
        StorageResult s=read_exact(size);
        uint32_t duration=DWT->CYCCNT-start;
        if (s!=ST_OK) { ++r->rate[lane].errors; finish_at(s,SD16_OP_READ,position); return; }
        benchmark_read_cycles+=duration;
        benchmark_cpu_cycles+=storage_sd.cpu_cycles-cpu_before;
        samples[sample_at++]=duration;
        sample_cycles+=duration;
        lane_bytes+=size;
        position+=size;
        if (sample_at==SAMPLES) {
            latency(&r->rate[lane],size,lane_bytes,sample_cycles,sample_at,samples);
            r->rate[lane].single_reads=storage_sd.single_reads-lane_single;
            r->rate[lane].multi_reads=storage_sd.multi_reads-lane_multi;
            uint32_t bps=r->rate[lane].bytes_per_sec;
            if (lane<7 && bps>total_read_peak) total_read_peak=bps;
            r->read_bps=total_read_peak;
            r->benchmark_cpu_ppm=(uint32_t)(benchmark_cpu_cycles*1000000U/benchmark_read_cycles);
            ++r->read_completed_lanes;
            ++lane; sample_at=0; sample_cycles=0; lane_bytes=0;
            lane_single=storage_sd.single_reads; lane_multi=storage_sd.multi_reads;
            dirty=true;
        }
    }
    if (lane==14) finish(ST_OK);
}

static void write_step(void)
{
    StorageResult status=ST_OK;
    size_t count=0;
    switch (action) {
    case CREATE:
        storage_temp_name(temp,++nonce);
        status=storage_open(&file,temp,ST_CREATE_NEW);
        if (status==ST_EXISTS && sample_at++<31) return;
        if (status!=ST_OK) break;
        r->rate[14]=(Sd16Rate){0};
        invalidate_space();
        owned=true; r->temp_state=SD16_TEMP_OWNED; sample_at=0; sample_cycles=0; position=0; write_crc=read_crc=0; r->integrity=0;
        action=WRITE;
        break;
    case WRITE: {
        for (unsigned i=0;i<sizeof io.data;++i) io.data[i]=storage_pattern(position+i);
        uint32_t start=DWT->CYCCNT;
        status=storage_write(file,io.data,sizeof io.data,&count);
        uint32_t cycles=DWT->CYCCNT-start;
        if (status!=ST_OK || count!=sizeof io.data) {
            if (status==ST_OK) status=ST_NO_SPACE;
            ++r->rate[14].errors;
            break;
        }
        samples[sample_at++]=cycles;
        if (!position || cycles<r->rate[14].min_cycles) r->rate[14].min_cycles=cycles;
        if (!position || cycles>r->rate[14].max_cycles) r->rate[14].max_cycles=cycles;
        sample_cycles+=cycles;
        write_crc=storage_crc32(write_crc,io.data,count);
        position+=(uint32_t)count;
        if (position==FILE_BYTES) action=SYNC;
        break;
    }
    case SYNC:
        open_mark=DWT->CYCCNT;
        status=storage_sync(file);
        if (status==ST_OK) action=CLOSE_WRITE;
        break;
    case CLOSE_WRITE:
        status=storage_close(file);
        if (status==ST_OK) {
            uint32_t min=r->rate[14].min_cycles,max=r->rate[14].max_cycles;
            latency(&r->rate[14],STORAGE_BATCH,FILE_BYTES,sample_cycles,sample_at,samples);
            sample_cycles+=DWT->CYCCNT-open_mark;
            r->rate[14].min_cycles=min; r->rate[14].max_cycles=max;
            r->write_bps=sample_cycles?(uint32_t)((uint64_t)FILE_BYTES*CPU/sample_cycles):0;
            r->expected_crc=write_crc;
            file=0; action=REOPEN;
        }
        break;
    case REOPEN:
        status=storage_open(&file,temp,ST_READ);
        if (status==ST_OK) status=storage_size(file,&file_size);
        if (status==ST_OK && file_size!=FILE_BYTES) status=ST_INTEGRITY;
        if (status==ST_OK) { position=0; action=VERIFY; }
        break;
    case VERIFY:
        status=storage_read(file,io.data,sizeof io.data,&count);
        if (status!=ST_OK) break;
        if (count!=sizeof io.data) { status=ST_INTEGRITY; break; }
        for (unsigned i=0;i<count;++i)
            if (io.data[i]!=storage_pattern(position+i)) { status=ST_INTEGRITY; break; }
        read_crc=storage_crc32(read_crc,io.data,count);
        r->actual_crc=read_crc;
        if (status!=ST_OK) break;
        position+=(uint32_t)count;
        if (position==FILE_BYTES) {
            if (read_crc!=write_crc) { status=ST_INTEGRITY; break; }
            status=storage_close(file);
            if (status==ST_OK) { file=0; r->integrity=1; action=DELETE_ASK; }
        }
        break;
    default: break;
    }
    dirty=true;
    if (status!=ST_OK) finish_at(status,SD16_OP_WRITE,position);
}

static void combine_step(void)
{
    uint32_t n=file_size-position;
    if (!n) {
        StorageResult s=storage_seek(file,0,ST_SEEK_SET);
        if (s!=ST_OK) { finish_at(s,SD16_OP_COMBINED_SEEK,0); return; }
        position=0; n=file_size;
    }
    if (n>4096U) n=4096U;
    memset(io.data,0x37,n);
    uint64_t cpu=storage_sd.cpu_cycles;
    overlap_spi=overlap_dma2d=false;
    size_t count=0;
    StorageResult s=storage_read(file,io.data,n,&count);
    combined_cpu+=storage_sd.cpu_cycles-cpu;
    if (s!=ST_OK || count!=n) { finish_at(s==ST_OK?ST_EOF:s,SD16_OP_COMBINED_READ,position); return; }
    combined_bytes+=count;
    r->overlap_spi_reads+=overlap_spi;
    r->overlap_dma2d_reads+=overlap_dma2d;
    uint32_t ordinal=r->combined_reads++;
    if (ordinal<2) {
        uint32_t hash=storage_crc32(0,io.data,count);
        s=storage_seek(file,position,ST_SEEK_SET);
        if (s!=ST_OK) { finish_at(s,SD16_OP_COMBINED_SEEK,position); return; }
        s=storage_read(file,io.data,n,&count);
        if (s!=ST_OK || count!=n || storage_crc32(0,io.data,count)!=hash) {
            finish_at(s==ST_OK?ST_INTEGRITY:s,SD16_OP_COMBINED_READ,position); return;
        }
        ++r->combined_checked;
        previous_frame=0;
    }
    position+=n;
    uint32_t elapsed=ticks-combined_start;
    r->combined_elapsed_ms=elapsed;
    if (elapsed) {
        r->combined_bps=(uint32_t)(combined_bytes*1000U/elapsed);
        r->combined_cpu_ppm=(uint32_t)(combined_cpu*1000000U/((uint64_t)elapsed*(CPU/1000U)));
    }
    r->fps_intervals=combined_frames;
    if (combined_ticks) r->fps_milli=(uint32_t)((uint64_t)combined_frames*CPU*1000U/combined_ticks);
}

static void accept(void)
{
    if (page==CARD && !storage_get_status()) remount();
    if (page==FILE_SYSTEM) {
        StorageResult s=storage_space(&volume);
        r->scan_status=s==ST_OK?1:2;
        report_result(s,SD16_OP_SCAN,0,0,0);
    }
    if (page==REMOUNT) remount();
    if (page==READ_TEST || page==COMBINED) {
        StorageResult s=open_selected();
        if (s!=ST_OK) {
            if (page==READ_TEST) r->read_state=SD16_FAILED;
            lane=0;
            finish_at(s,SD16_OP_OPEN,0);
            return;
        }
        report_result(ST_OK,SD16_OP_OPEN,0,file_size,0);
        position=sample_at=lane=0; sample_cycles=lane_bytes=0;
        if (page==READ_TEST) {
            for (unsigned i=0;i<14;++i) r->rate[i]=(Sd16Rate){0};
            r->read_state=SD16_RUNNING;
            r->read_completed_lanes=0;
            total_read_peak=0; benchmark_read_cycles=benchmark_cpu_cycles=0;
            r->read_bps=r->benchmark_cpu_ppm=0;
            lane_single=storage_sd.single_reads; lane_multi=storage_sd.multi_reads;
            r->seek_count=r->seek_min=r->seek_mean=r->seek_max=0; seek_total=0;
            action=READ;
        } else {
            r->combined_reads=r->combined_checked=r->full_frames=r->frame_integrity=0;
            r->overlap_spi_reads=r->overlap_dma2d_reads=0;
            r->fps_milli=r->combined_bps=r->combined_cpu_ppm=r->combined_elapsed_ms=0;
            combined_ticks=combined_bytes=combined_cpu=0;
            combined_frames=previous_frame=r->fps_intervals=0;
            combined_start=ticks;
            action=COMBINE;
        }
    }
    if (page==WRITE_TEST || page==INTEGRITY) {
        if (owned || !storage_get_status()) { set_error(owned?ST_BUSY:ST_NOT_MOUNTED); return; }
        confirmation=1;
    }
}

static void on_event(InputEvent event)
{
    if (event.type!=BUTTON_PRESS && event.type!=BUTTON_REPEAT) return;
    InputButton button=(InputButton)event.button;
    if (event.type==BUTTON_REPEAT && button!=BUTTON_DOWN && button!=BUTTON_UP) return;
    if (confirmation) {
        if (button==BUTTON_B) confirmation=0;
        if (button==BUTTON_A && ++confirmation==3) { confirmation=0; sample_at=0; r->temp_state=SD16_TEMP_NONE; action=CREATE; }
    } else if (action==DELETE_ASK) {
        if (button==BUTTON_A || button==BUTTON_B) {
            StorageResult s=ST_OK;
            if (button==BUTTON_A) {
                s=owned && storage_get_status()?storage_remove(temp):ST_NOT_MOUNTED;
                invalidate_space();
                r->temp_state=s==ST_OK?SD16_TEMP_REMOVED:SD16_TEMP_UNCERTAIN;
            } else r->temp_state=SD16_TEMP_KEPT;
            owned=false;
            finish_at(s,SD16_OP_DELETE,0);
        }
    } else if (action!=IDLE) {
        if (button==BUTTON_B && (action==READ || action==COMBINE)) finish(ST_OK);
    } else if (page==MENU_SIZE) {
        if (button==BUTTON_UP) mode=(mode+MENU_SIZE-1)%MENU_SIZE;
        if (button==BUTTON_DOWN) mode=(mode+1)%MENU_SIZE;
        if (button==BUTTON_A) {
            page=mode; set_error(ST_OK);
            if (page==BROWSER) open_browser();
        }
    } else if (button==BUTTON_B) {
        close_browser(); page=MENU_SIZE;
    } else if (page==BROWSER) browser_action(button);
    else if (button==BUTTON_A) accept();
    dirty=true;
}

static void publish(void)
{
    const StorageCard *c=storage_get_info();
    r->stage=active_stage();
    r->kernel_hz=c->kernel_hz; r->init_hz=c->init_hz; r->sd_hz=c->sd_hz; r->card_type=c->type;
    r->block_size=c->sector_size; r->blocks=c->sectors; r->bus_width=c->bus_width; r->card_state=c->card_state;
    for (unsigned i=0;i<4;++i) { r->cid[i]=c->cid[i]; r->csd[i]=c->csd[i]; }
    for (unsigned i=0;i<6;++i) r->product[i]=c->product[i];
    for (unsigned i=0;i<sizeof temp;++i) r->temporary[i]=temp[i];
    r->manufacturer=c->manufacturer; r->filesystem=volume.type;
    r->clusters=volume.clusters; r->free_clusters=volume.free_clusters; r->cluster_bytes=volume.cluster_bytes;
    r->capacity=(uint64_t)c->sectors*c->sector_size;
    if (!storage_get_status() && volume.free_valid) invalidate_space();
    r->fs_capacity=volume.bytes; r->fs_free=volume.free_bytes; r->free_valid=volume.free_valid;
    r->mount_attempts=storage_sd.mount_attempts; r->mount_failures=storage_sd.mount_failures;
    r->read_bytes=storage_sd.read_bytes; r->written_bytes=storage_sd.written_bytes;
    r->cache_cycles=storage_sd.cache_cycles; r->wait_cycles=storage_sd.wait_cycles; r->cpu_cycles=storage_sd.cpu_cycles;
    r->reads=storage_sd.reads; r->writes=storage_sd.writes; r->crc_errors=storage_sd.crc_errors;
    r->sd_errors=storage_sd.failures; r->scan_timeouts=storage_sd.scan_timeouts;
    r->timeouts=storage_sd.timeouts; r->idma_errors=storage_sd.idma_errors; r->recoveries=storage_sd.recovery_count;
    if (!r->first_error[0]) for (unsigned i=0;i<12;++i) r->first_error[i]=storage_sd.first_error[i];
    uint32_t irq_mask=__get_PRIMASK();
    __disable_irq();
    uint32_t poll_count=polls, poll_missed=missed, poll_max=max_interval;
    uint64_t poll_elapsed=poll_cycles;
    __set_PRIMASK(irq_mask);
    r->polling_missed=poll_missed; r->polling_max_cycles=poll_max; r->polling_count=poll_count;
    if (poll_elapsed && poll_count>1)
        r->polling_hz_milli=(uint64_t)(poll_count-1U)*CPU*1000U/poll_elapsed;
    r->spi_errors=bringup_display_dma.faults; r->dma2d_errors=dma2d.errors;
    r->spi_blocks=bringup_display_dma.blocks; r->dma2d_jobs=dma2d.completed;
    r->temp_owned=owned; r->storage_guards=(!c->sectors || storage_sd_guards()) &&
        io.pre==0xf173429dU && io.post==0xd924371fU;
    r->status=detach_needed?4:storage_get_status()?2:1;
}

void bringup_main(void)
{
    bringup_platform_init(); bringup_led_init();
    r->magic=SD16_MAGIC; r->version=2; r->size=sizeof *r; r->status=1;
    performance_begin();
    bringup_display_dma.magic=0x4c444d31; bringup_display_dma.version=4;
    bringup_display_dma.early.dbgmcu_idcode=bringup_device_id;
    bringup_display_dma.v4.profile=DISPLAY_DMA_PROFILE;
    if (!board_lcd_prepare_counter() || board_lcd_gpio_init()) performance_stop(DMA_SETUP);
    r->cpu_hz=spi.job.core_hz=board_dma_clock_init();
    if (!spi.job.core_hz) performance_stop(DMA_CLOCK);
    bringup_display_dma.cpu_hz=spi.job.core_hz;
    performance_enable_caches();
    bringup_display_dma.cache_mode=(SCB->CCR & SCB_CCR_DC_Msk)!=0;
    unsigned err=dma_lcd_init();
    if (!err) err=board_dma_irq_start();
    if (!err) err=board_lcd_set_rate(HIGH_SCK_HZ);
    if (err) performance_stop(err);
    r->spi_hz=spi.job.sck=bringup_display_dma.sck_hz;
    GfxSurface a,b;
    if (!gfx_surface(&a,fb[0].pixels,DMA_FRAME_BYTES,480,320,240,GFX_RGB565_WIRE,true) ||
        !gfx_surface(&b,fb[1].pixels,DMA_FRAME_BYTES,480,320,240,GFX_RGB565_WIRE,true) ||
        !gfx_frames_init(&frames,&a,&b) || !gfx_dma2d_init(&dma2d,spi.job.core_hz,false)) performance_stop(0x160f);
    for (unsigned i=0;i<2;++i) {
        memset(fb[i].before,0x5a,32); memset(fb[i].after,0xa5,32);
        bringup_display_dma.v4.frame_base[i]=(uintptr_t)fb[i].pixels;
    }
    io.pre=0xf173429dU; io.post=0xd924371fU;
    renderer.backend=gfx_dma2d_backend(&dma2d); transport=graphics_spi(&spi);
    storage_init(); input_start();
    nonce=DWT->CYCCNT^(*(const uint32_t *)UID_BASE);
    redraw();
    while (frames.transmitting>=0) complete_graphics();
    remount();
    uint32_t last_ui=0;
    for (;;) {
        storage_idle();
        if (action!=COMBINE && rendering) {
            GfxResult s=gfx_poll(&renderer);
            graphics_check(s);
            if (s==GFX_OK && frames.transmitting<0) { present(rendering); rendering=NULL; }
        }
        InputEvent event;
        uint32_t mask=__get_PRIMASK();
        __disable_irq();
        bool have=input_poll_event(&input,&event);
        __set_PRIMASK(mask);
        if (have) on_event(event);
        if (action==READ) read_step();
        else if (action==COMBINE) combine_step();
        else if (action>=CREATE && action<=VERIFY && frames.transmitting<0) write_step();
        if (ticks-last_ui>=75U) {
            publish();
            if (!canaries() || !r->storage_guards) performance_stop(0x1610);
            redraw();
            last_ui=ticks;
        }
    }
}
