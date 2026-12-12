#include "platform.h"
#include "diagnostic_policy.h"
#include "storage_diagnostics.h"
#include "system_core.h"
#include "record.h"
#include "battery.h"
#include "xmb_app.h"
#include "../game/runtime.h"
#include "FreeRTOS.h"
#include "task.h"
#include "../bringup/display_highspeed/highspeed.h"
#include <string.h>

enum { SYSTEM, DISPLAY, GRAPHICS, INPUT, RGB, CARD, BROWSER, BENCH, COMBINED, RTOS, BATTERY, PAGE_COUNT };
static const char *const labels[]={"SYSTEM INFORMATION","DISPLAY TEST","GRAPHICS TEST","INPUT TEST","RGB TEST",
    "SD CARD INFORMATION","FILE BROWSER","STORAGE BENCHMARK","COMBINED RTOS LOAD","RTOS INFORMATION","BATTERY TEST"};
static const char *const names[]={"UP","DOWN","LEFT","RIGHT","A","B","START","SELECT","L","R"};
static const uint8_t colors[]={0,RGB_R,RGB_G,RGB_B,RGB_R|RGB_G,RGB_R|RGB_B,RGB_G|RGB_B,RGB_ALL};
static const char *const color_names[]={"OFF","RED","GREEN","BLUE","YELLOW","MAGENTA","CYAN","WHITE"};
static const enum HighPattern patterns[]={HIGH_RED,HIGH_GREEN,HIGH_BLUE,HIGH_WHITE,HIGH_BLACK,HIGH_BARS,HIGH_CHECKER1};
static volatile ConsoleDiagnostics *const diag=&console_diagnostics;
static unsigned page=PAGE_COUNT, menu, pattern, color, rtos_page;
static WriteConsent consent;
static bool dirty=true;
static uint32_t last_input_mask;
static SystemStorageView storage_view;
static bool combined;
static const uint32_t ink=0xffeaf1ffU, background=0xff112139U, accent=0xff77e4b7U;

static void line(GfxSurface *surface,unsigned row,const char *text)
{
    gfx_text(surface,8,42+(int)row*15,text,1,ink);
}
static void number(GfxSurface *surface,unsigned row,const char *label,uint32_t value)
{
    char buf[53], reverse[10];
    size_t n=strlen(label);
    memcpy(buf,label,n);
    unsigned digits=0;
    do { reverse[digits++]=(char)('0'+value%10U); value/=10U; } while (value);
    while (digits) buf[n++]=reverse[--digits];
    buf[n]=0;
    line(surface,row,buf);
}

static void draw_menu(GfxSurface *s)
{
    for (unsigned i=0;i<PAGE_COUNT;++i) {
        if (i==menu) gfx_rect(s,(GfxRect){4,39+(int)i*15,312,14},0xff17585aU,true);
        line(s,i,labels[i]);
    }
    line(s,11,diag->mounted?"SD READY   A: OPEN   B: XMB":"NO SD   A: OPEN   B: XMB");
}

static void draw_card(GfxSurface *s)
{
    const StorageCard *card=&storage_view.card;
    line(s,0,diag->mounted?(diag->filesystem==32?"FAT32 MOUNTED":"FAT16 MOUNTED"):"NOT MOUNTED");
    line(s,1,card->product);
    number(s,2,"SECTORS ",card->sectors);
    number(s,3,"SIZE MiB ",card->sectors/2048U);
    number(s,4,"CLOCK Hz ",card->sd_hz);
    number(s,5,"BUS WIDTH ",card->bus_width);
    if (storage_view.volume.free_valid) number(s,6,"FREE MiB ",(uint32_t)(storage_view.volume.free_bytes>>20));
    else line(s,6,"FREE SPACE UNKNOWN");
    line(s,8,"A: REMOUNT   RIGHT: SCAN FREE SPACE");
}

static void draw_input(GfxSurface *s)
{
    const InputSnapshot snapshot=console_input();
    for (unsigned i=0;i<10;++i) {
        GfxRect key={8+(int)(i%5)*62,48+(int)(i/5)*44,58,34};
        uint32_t paint=(snapshot.stable&(1U<<i))?0xff21945bU:
            ((diag->buttons_seen&diag->buttons_released)&(1U<<i))?0xff356c74U:0xff30435cU;
        gfx_rect(s,key,paint,true);
        gfx_text(s,key.x+4,key.y+11,names[i],1,ink);
    }
    number(s,6,"POLL MISSES ",diag->missed);
    number(s,7,"DROPPED EVENTS ",diag->queue_dropped);
    line(s,8,"START + SELECT: EXIT INPUT TEST");
}
static void draw_page(GfxSurface *s)
{
    const StorageEntry *entry=storage_view.entry_valid?&storage_view.entry:NULL;
    switch (page) {
    case SYSTEM: {
        BatteryReading battery=battery_snapshot();
        line(s,0,FW_VERSION);
        number(s,1,"CPU Hz ",diag->cpu_hz);
        number(s,2,"LCD SPI Hz ",diag->lcd_hz);
        line(s,3,"I-CACHE AND D-CACHE ON");
        line(s,5,"AUDIO HAL: NOT IMPLEMENTED");
        line(s,6,battery_adc_label(battery.adc_status));
        if (battery.status==BATTERY_ESTIMATE) {
            number(s,7,"BATTERY mV ",battery.filtered_mv);
            number(s,8,"ESTIMATED CHARGE % ",battery.percent);
            number(s,9,"PA0 mV ",battery.input_mv);
            number(s,10,"VDDA mV ",battery.vdda_mv);
        } else line(s,7,"BATTERY UNKNOWN");
        break;
    }
    case BATTERY: {
        BatteryTest t=battery_diagnostic();
        line(s,0,battery_adc_label(t.adc_status));
        line(s,1,battery_reason_label(t.invalid_reason));
        number(s,2,"PA0 RAW MEAN ",t.pa0_mean);
        number(s,3,"PA0 RAW MIN ",t.pa0_min);
        number(s,4,"PA0 RAW MAX ",t.pa0_max);
        number(s,5,"VREFINT RAW MEAN ",t.ref_mean);
        number(s,6,"VREFINT RAW MIN ",t.ref_min);
        number(s,7,"VREFINT RAW MAX ",t.ref_max);
        number(s,8,"PA0 mV ",t.input_mv);
        number(s,9,"VDDA mV ",t.vdda_mv);
        number(s,10,"BATTERY RAW mV ",t.raw_mv);
        break;
    }
    case GRAPHICS:
        gfx_circle(s,181,118,27,0xff33dca2U,true);
        gfx_line(s,76,190,268,72,0xffebad30U);
        gfx_rect(s,(GfxRect){222,135,57,37},0xffbf527dU,false);
        line(s,10,"DMA2D TILE + GRAPHICS PRIMITIVES");
        break;
    case INPUT: draw_input(s); break;
    case RGB:
        line(s,0,color_names[color]);
        line(s,2,"LEFT / RIGHT: CHANGE LED COLOR");
        break;
    case CARD: draw_card(s); break;
    case BROWSER:
        line(s,0,storage_view.directory);
        if (entry) {
            line(s,2,entry->directory?"DIRECTORY":"FILE");
            line(s,3,entry->name);
            if (!entry->directory) number(s,4,"BYTES ",entry->size);
        } else line(s,2,"NO ENTRY");
        line(s,6,"DOWN: NEXT   UP: REWIND   LEFT: PARENT");
        line(s,7,"A: OPEN DIRECTORY OR SELECT FILE");
        line(s,8,"SELECTED FILE");
        line(s,9,storage_view.selected);
        break;
    case BENCH:
        line(s,0,*storage_view.selected?storage_view.selected:"SELECT FILE IN BROWSER");
        if (consent.presses) {
            line(s,2,"CREATE AND WRITE A NEW 4 MiB TEMP FILE?");
            line(s,3,"A: CONFIRM   B: CANCEL");
        } else if (storage_view.job==CONSOLE_SD_WRITE || storage_view.job==CONSOLE_SD_VERIFY) {
            line(s,2,"WRITING / VERIFYING. PLEASE WAIT.");
        } else {
            line(s,2,"A: READ   RIGHT: REQUEST WRITE");
            number(s,3,"READ B/s ",diag->read_bps);
            number(s,4,"WRITE B/s ",diag->write_bps);
            if (diag->write_verified) line(s,5,"CRC AND FILE CONTENT VERIFIED");
            if (diag->temporary[0]) {
                char temp[16];
                for (unsigned i=0;i<sizeof temp;++i) temp[i]=diag->temporary[i];
                line(s,6,temp);
            }
        }
        break;
    case COMBINED:
        line(s,0,*storage_view.selected?storage_view.selected:"SELECT FILE IN BROWSER");
        line(s,1,"A: START (FILE >= 4 MiB)   B: STOP");
        number(s,3,"FULL FRAMES ",diag->frames);
        number(s,4,"PIPELINE milliFPS ",diag->pipeline_fps_milli);
        number(s,5,"SD B/s ",diag->combined_bps);
        number(s,6,"POLL MISSES ",diag->missed);
        number(s,7,"FRAME INTEGRITY MASK ",diag->frame_integrity);
        break;
    case RTOS: {
        static const char *const stack_labels[]={
            "INPUT P4 UNUSED WORDS ", "GRAPHICS P3 UNUSED WORDS ", "STORAGE P2 UNUSED WORDS ",
            "SYSTEM P1 UNUSED WORDS ", "IDLE P0 UNUSED WORDS "};
        line(s,0,"FreeRTOS " tskKERNEL_VERSION_NUMBER);
        if (!rtos_page) {
            line(s,1,system_record.scheduler==taskSCHEDULER_RUNNING?"SCHEDULER RUNNING":"SCHEDULER NOT RUNNING");
            number(s,2,"CPU Hz ",system_record.cpu_hz);
            number(s,3,"UPTIME ms ",system_record.uptime);
            number(s,4,"TASKS ",system_record.tasks);
            for (unsigned i=0;i<SYS_TASK_COUNT;++i)
                number(s,5+i,stack_labels[i],system_record.high_water[i]);
            line(s,10,"RIGHT: LOAD / ERRORS");
        } else {
            number(s,1,"INPUT milliHz ",system_record.input_hz_milli);
            number(s,2,"PIPELINE milliFPS ",diag->pipeline_fps_milli);
            number(s,3,"IDLE ENTRIES ",system_record.idle_entries);
            line(s,4,diag->mounted?"STORAGE MOUNTED":"STORAGE NOT MOUNTED");
            number(s,5,"SD / IDMA ERRORS ",system_record.sd_errors+system_record.idma_errors);
            number(s,6,"SPI / DMA2D ERRORS ",system_record.spi_errors+system_record.dma2d_errors);
            number(s,7,"INPUT QUEUE OVERFLOWS ",system_record.input_queue_overflow);
            number(s,8,"STORAGE QUEUE OVERFLOWS ",system_record.storage_queue_overflow);
            number(s,9,"STACK OVERFLOWS ",system_record.stack_overflows);
            line(s,10,"LEFT: TASKS / STACKS");
        }
        break;
    }
    default: break;
    }
}

static void draw(void)
{
    if (!dirty || console_display_busy() || console_render_busy() || storage_view.job==CONSOLE_SD_COMBINED) return;
    GfxFrame *frame=console_begin_frame();
    if (!frame) return;
    GfxSurface *s=&frame->surface;
    if (page==DISPLAY) {
        for (unsigned y=0;y<DMA_LCD_H;++y)
            high_render_row(gfx_native_pixel(s,0,y),y,patterns[pattern],0);
        gfx_rect(s,(GfxRect){0,216,320,24},background,true);
        gfx_text(s,8,224,"LEFT / RIGHT: PATTERN   B: BACK",1,ink);
    } else {
        gfx_clear(s,background);
        gfx_text(s,8,9,page==PAGE_COUNT?"HARDWARE DIAGNOSTICS":labels[page],2,accent);
        if (page==PAGE_COUNT) draw_menu(s);
        else draw_page(s);
        if (page!=PAGE_COUNT && page!=INPUT && !consent.presses) {
            gfx_text(s,8,224,storage_error_name((StorageResult)diag->storage_result),1,accent);
            gfx_text(s,236,224,"B: BACK",1,ink);
        }
    }
    xmb_app_overlay(s);
    if (page==GRAPHICS) console_dma_banner(frame,(GfxRect){16,81,45,67},0xf800);
    else console_present(frame);
    dirty=false;
}

static void to_menu(void)
{
    if (page==BROWSER) system_storage_command(SYS_DIRECTORY_CLOSE);
    if (page==RGB) system_led_restore();
    page=PAGE_COUNT;
    diag->stage=0;
}

static void handle(InputEvent event)
{
    if (event.type!=BUTTON_PRESS && event.type!=BUTTON_REPEAT) return;
    unsigned key=event.button;
    if (event.type==BUTTON_REPEAT && key!=BUTTON_DOWN && key!=BUTTON_UP) return;
    ConsoleSdJob job=storage_view.job;
    if (job!=CONSOLE_SD_IDLE) {
        if (key==BUTTON_B) system_storage_command(SYS_STOP);
        dirty=true;
        return;
    }
    if (consent.presses) {
        if (key==BUTTON_A && console_write_confirm(&consent,event.type==BUTTON_PRESS))
            (void)system_storage_command(SYS_WRITE_TEST);
        if (key==BUTTON_B) consent.presses=0;
    } else if (page==INPUT) {
        const uint32_t exit=(1U<<BUTTON_START)|(1U<<BUTTON_SELECT);
        if ((console_input().stable&exit)==exit) to_menu();
    } else if (page==PAGE_COUNT) {
        if (key==BUTTON_B) xmb_app_return();
        if (key==BUTTON_UP) menu=(menu+PAGE_COUNT-1U)%PAGE_COUNT;
        if (key==BUTTON_DOWN) menu=(menu+1U)%PAGE_COUNT;
        if (key==BUTTON_A) {
            page=menu;
            if (page==BROWSER) (void)system_storage_command(SYS_DIRECTORY_OPEN);
            if (page==RGB) system_led(colors[color]);
        }
    } else if (key==BUTTON_B) to_menu();
    else if (page==RTOS && (key==BUTTON_LEFT || key==BUTTON_RIGHT)) rtos_page=key==BUTTON_RIGHT;
    else if (page==DISPLAY && (key==BUTTON_LEFT || key==BUTTON_RIGHT)) {
        unsigned n=sizeof patterns/sizeof *patterns;
        pattern=(pattern+(key==BUTTON_LEFT?n-1U:1U))%n;
    } else if (page==RGB && (key==BUTTON_LEFT || key==BUTTON_RIGHT)) {
        color=(color+(key==BUTTON_LEFT?7U:1U))%8U;
        system_led(colors[color]);
    } else if (page==CARD) {
        if (key==BUTTON_A) (void)system_storage_command(SYS_MOUNT);
        if (key==BUTTON_RIGHT) (void)system_storage_command(SYS_SCAN);
    } else if (page==BROWSER) {
        if (key==BUTTON_DOWN) (void)system_storage_command(SYS_DIRECTORY_NEXT);
        if (key==BUTTON_UP) (void)system_storage_command(SYS_DIRECTORY_OPEN);
        if (key==BUTTON_LEFT) (void)system_storage_command(SYS_DIRECTORY_PARENT);
        if (key==BUTTON_A) (void)system_storage_command(SYS_DIRECTORY_SELECT);
    } else if (page==BENCH) {
        if (key==BUTTON_A) (void)system_storage_command(SYS_READ_TEST);
        if (key==BUTTON_RIGHT) consent.presses=1;
    } else if (page==COMBINED && key==BUTTON_A) (void)system_storage_command(SYS_COMBINED);
    diag->stage=page==PAGE_COUNT?0:page+1U;
    dirty=true;
}

void system_graphics_task(void *unused)
{
    (void)unused;
    game_init();
    uint32_t published=0, wake=0;
    for (;;) {
        system_task_count(SYS_GRAPHICS);
        console_spi_service((wake&SYS_WAKE_SPI)!=0);
        console_display_poll();
        if (system_storage_view(&storage_view)) {
            xmb_app_storage(&storage_view);
            bool enable=storage_view.job==CONSOLE_SD_COMBINED;
            if (enable && !combined) console_combined_begin();
            else if (!enable && combined) console_combined_end();
            combined=enable;
            dirty=true;
        }
        InputEvent event;
        while (system_input_receive(&event)) {
            if (game_active()) { game_input(event); continue; }
            if (!xmb_app_filter_event(&event)) continue;
            if (xmb_app_active()) xmb_app_event(event);
            else handle(event);
        }
        if (!game_active()) xmb_app_step();
        if (xmb_app_overlay_dirty()) dirty=true;
        if (!xmb_app_active() && page==INPUT) {
            const uint32_t mask=console_input().stable;
            const uint32_t exit=(1U<<BUTTON_START)|(1U<<BUTTON_SELECT);
            if ((mask&exit)==exit) { to_menu(); dirty=true; }
            if (mask!=last_input_mask) { last_input_mask=mask; dirty=true; }
        }
        if (console_ms()-published>=75U) {
            console_platform_publish();
            published=console_ms();
            if (page==RTOS || page==SYSTEM || page==BATTERY) dirty=true;
        }
        if (game_active()) game_step();
        else if (combined) console_combined_render();
        else if (xmb_app_active()) xmb_app_draw();
        else draw();
        console_spi_service(false);
        wake=system_graphics_wait(console_display_busy()||console_render_busy()?1:10);
    }
}

void bringup_main(void)
{
    system_early_init();
    console_platform_start();
    system_start();
}
