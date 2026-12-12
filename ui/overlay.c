#include "overlay.h"
#include "battery.h"
#include "record.h"
#include "xmb_record.h"
#include "locale.h"
#include "../firmware/platform.h"

extern char _rtos_ram_start, _rtos_ram_end, _performance_axi_end, _stack_bottom;

static uint32_t updated, old_intervals, old_frames, old_uptime, old_sd_bytes;
static uint64_t old_sum;
static unsigned mode_seen, lang;
static __attribute__((section(".rtos_ram.xmb"))) char lines[16][64];
static unsigned line_count;

static void append(char *dst,unsigned *size,const char *text)
{
    while (*text && *size<63) dst[(*size)++]=*text++;
    dst[*size]=0;
}

static void decimal(char *dst,unsigned *used,uint32_t value)
{
    char digits[10];
    unsigned n=0;
    do { digits[n++]=(char)('0'+value%10U); value/=10U; } while (value);
    while (n && *used<63) dst[(*used)++]=digits[--n];
    dst[*used]=0;
}

static void value(const char *label,uint32_t n,const char *unit)
{
    if (line_count>=sizeof lines/sizeof *lines) return;
    unsigned len=0;
    char *dst=lines[line_count++];
    append(dst,&len,xmb_translate(lang,label)); decimal(dst,&len,n); append(dst,&len,unit);
}

bool xmb_overlay_update(unsigned mode,unsigned language,uint32_t now)
{
    if (mode==mode_seen && language==lang && (!mode || now-updated<250U)) return false;
    lang=language;
    uint32_t elapsed=now-updated;
    uint32_t sd_bytes=console_sd_read_bytes();
    uint32_t sd_rate=elapsed && mode_seen?(uint32_t)((uint64_t)(sd_bytes-old_sd_bytes)*1000U/elapsed/1024U):0;
    old_sd_bytes=sd_bytes;
    if (!mode_seen || !mode) {
        old_intervals=xmb_record.intervals;
        old_sum=xmb_record.sum_cycles;
        old_frames=system_record.frames;
        old_uptime=system_record.uptime;
    }
    mode_seen=mode;
    updated=now;
    line_count=0;
    if (!mode) return true;
    uint32_t intervals=xmb_record.intervals;
    uint64_t sum=xmb_record.sum_cycles;
    uint32_t delta=intervals-old_intervals;
    uint32_t fps=0, frame_us=0;
    if (delta && sum>old_sum && system_record.cpu_hz) {
        frame_us=(uint32_t)((sum-old_sum)*1000000U/(delta*(uint64_t)system_record.cpu_hz));
        fps=frame_us?1000000U/frame_us:0;
    } else if (system_record.frames>old_frames && system_record.uptime>old_uptime &&
               system_record.pipeline_fps_milli && system_record.uptime-old_uptime<1000U) {
        fps=system_record.pipeline_fps_milli/1000U;
        frame_us=1000000000U/system_record.pipeline_fps_milli;
    }
    old_intervals=intervals; old_sum=sum;
    old_frames=system_record.frames; old_uptime=system_record.uptime;
    unsigned len=0;
    if (fps) {
        decimal(lines[line_count],&len,fps);
        append(lines[line_count],&len," FPS  ");
        decimal(lines[line_count],&len,frame_us/1000U);
        append(lines[line_count],&len,".");
        decimal(lines[line_count],&len,frame_us/100U%10U);
        append(lines[line_count],&len," ms");
    } else append(lines[line_count],&len,"-- FPS  -- ms");
    ++line_count;
    if (mode<2) return true;
    value("CPU ",system_record.cpu_hz/1000000U," MHz");
    value("AXI ",(uint32_t)((uintptr_t)&_performance_axi_end-0x24000000U+
                              (0x24080000U-(uintptr_t)&_stack_bottom))/1024U," KiB");
    value("DTCM ",(uint32_t)((uintptr_t)&_rtos_ram_end-(uintptr_t)&_rtos_ram_start)/1024U," KiB");
    value("Tasks ",system_record.tasks,"");
    value("SPI ",console_diagnostics.lcd_hz/1000U," kHz");
    value("SD ",sd_rate," KiB/s");
    value("Input ",system_record.input_hz_milli/1000U," Hz");
    value("Err ",system_record.spi_errors+system_record.dma2d_errors+system_record.sd_errors+system_record.idma_errors,"");
    value("Drop ",system_record.input_drops+system_record.input_queue_overflow+system_record.storage_queue_overflow,"");
    value("Up ",system_record.uptime/1000U," s");
    len=0;
    append(lines[line_count],&len,xmb_translate(lang,"Stack "));
    for (unsigned task=0;task<5;++task) {
        if (task) append(lines[line_count],&len,"/");
        decimal(lines[line_count],&len,system_record.high_water[task]);
    }
    ++line_count;
    value("Miss ",system_record.missed,"");
    BatteryReading battery=battery_snapshot();
    len=0;
    append(lines[line_count],&len,"ADC ");
    append(lines[line_count],&len,battery_adc_label(battery.adc_status));
    ++line_count;
    len=0;
    if (battery.status==BATTERY_ESTIMATE) {
        char *row=lines[line_count++];
        append(row,&len,"BAT ");
        decimal(row,&len,battery.filtered_mv);
        append(row,&len," mV  ~");
        decimal(row,&len,battery.percent);
        append(row,&len,"%");
        len=0;
        row=lines[line_count++];
        append(row,&len,"PA0 ");
        decimal(row,&len,battery.input_mv);
        append(row,&len," VDDA ");
        decimal(row,&len,battery.vdda_mv);
        append(row,&len," mV");
    } else {
        append(lines[line_count],&len,xmb_translate(lang,"Battery unknown"));
        ++line_count;
    }
    return true;
}

void xmb_overlay_draw(GfxSurface *s,unsigned mode,bool clock_left)
{
    if (!mode || !line_count) return;
    unsigned chars=0;
    for (unsigned i=0;i<line_count;++i) {
        unsigned n=(unsigned)xmb_text_width(lines[i]);
        if (n>chars) chars=n;
    }
    if (chars>27) chars=27;
    int x=6, y=clock_left?21:4;
    xmb_dim(s,(GfxRect){x,y,chars*6U+4U,line_count*8U+4U});
    for (unsigned i=0;i<line_count;++i)
        xmb_draw_tiny(s,x+2,y+2+(int)i*8,lines[i],chars,0xffeaf1ffU);
}
