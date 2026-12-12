#include "platform.h"
#include "diagnostic_policy.h"
#include "storage_diagnostics.h"
#include "../bringup/display_highspeed/highspeed.h"
#include <string.h>

enum { SYSTEM, DISPLAY, GRAPHICS, INPUT, RGB, CARD, BROWSER, BENCH, COMBINED, PAGE_COUNT };
static const char *const labels[]={"SYSTEM INFORMATION","DISPLAY TEST","GRAPHICS TEST","INPUT TEST","RGB TEST",
    "SD CARD INFORMATION","FILE BROWSER","STORAGE BENCHMARK","COMBINED LOAD"};
static const char *const names[]={"UP","DOWN","LEFT","RIGHT","A","B","START","SELECT","L","R"};
static const uint8_t colors[]={0,RGB_R,RGB_G,RGB_B,RGB_R|RGB_G,RGB_R|RGB_B,RGB_G|RGB_B,RGB_ALL};
static const char *const color_names[]={"OFF","RED","GREEN","BLUE","YELLOW","MAGENTA","CYAN","WHITE"};
static const enum HighPattern patterns[]={HIGH_RED,HIGH_GREEN,HIGH_BLUE,HIGH_WHITE,HIGH_BLACK,HIGH_BARS,HIGH_CHECKER1};
static volatile ConsoleDiagnostics *const diag=&console_diagnostics;
static unsigned page=PAGE_COUNT, menu, pattern, color;
static WriteConsent consent;
static bool dirty=true, mount_pending=true;
static uint32_t last_input_mask;
static StorageVolume volume;
static const uint32_t ink=0xffeaf1ffU, background=0xff112139U, accent=0xff77e4b7U;

static void line(GfxSurface *surface,unsigned row,const char *text)
{
    gfx_text(surface,8,42+(int)row*16,text,1,ink);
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
        if (i==menu) gfx_rect(s,(GfxRect){4,39+(int)i*16,312,14},0xff17585aU,true);
        line(s,i,labels[i]);
    }
    line(s,10,diag->mounted?"SD READY   A: OPEN":"SD NOT MOUNTED   A: OPEN");
}

static void draw_card(GfxSurface *s)
{
    const StorageCard *card=storage_get_info();
    line(s,0,diag->mounted?(diag->filesystem==32?"FAT32 MOUNTED":"FAT16 MOUNTED"):"NOT MOUNTED");
    line(s,1,card->product);
    number(s,2,"SECTORS ",card->sectors);
    number(s,3,"SIZE MiB ",card->sectors/2048U);
    number(s,4,"CLOCK Hz ",card->sd_hz);
    number(s,5,"BUS WIDTH ",card->bus_width);
    if (volume.free_valid) number(s,6,"FREE MiB ",(uint32_t)(volume.free_bytes>>20));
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
    const StorageEntry *entry=console_browser_entry();
    switch (page) {
    case SYSTEM:
        line(s,0,FW_VERSION);
        number(s,1,"CPU Hz ",diag->cpu_hz);
        number(s,2,"LCD SPI Hz ",diag->lcd_hz);
        line(s,3,"I-CACHE AND D-CACHE ON");
        line(s,5,"AUDIO HAL: NOT IMPLEMENTED");
        line(s,6,"BATTERY ADC: NOT IMPLEMENTED");
        line(s,7,"POWER MANAGEMENT: NOT IMPLEMENTED");
        number(s,8,"SPI DMA ERRORS ",diag->spi_errors);
        number(s,9,"DMA2D ERRORS ",diag->dma2d_errors);
        break;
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
        line(s,0,console_browser_path());
        if (entry) {
            line(s,2,entry->directory?"DIRECTORY":"FILE");
            line(s,3,entry->name);
            if (!entry->directory) number(s,4,"BYTES ",entry->size);
        } else line(s,2,"NO ENTRY");
        line(s,6,"DOWN: NEXT   UP: REWIND   LEFT: PARENT");
        line(s,7,"A: OPEN DIRECTORY OR SELECT FILE");
        line(s,8,"SELECTED FILE");
        line(s,9,console_selected_path());
        break;
    case BENCH:
        line(s,0,*console_selected_path()?console_selected_path():"SELECT FILE IN BROWSER");
        if (consent.presses) {
            line(s,2,"CREATE AND WRITE A NEW 4 MiB TEMP FILE?");
            line(s,3,"A: CONFIRM   B: CANCEL");
        } else if (console_sd_job()==CONSOLE_SD_WRITE || console_sd_job()==CONSOLE_SD_VERIFY) {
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
        line(s,0,*console_selected_path()?console_selected_path():"SELECT FILE IN BROWSER");
        line(s,1,"A: START (FILE >= 4 MiB)   B: STOP");
        number(s,3,"FULL FRAMES ",diag->frames);
        number(s,4,"PIPELINE milliFPS ",diag->pipeline_fps_milli);
        number(s,5,"SD B/s ",diag->combined_bps);
        number(s,6,"POLL MISSES ",diag->missed);
        number(s,7,"FRAME INTEGRITY MASK ",diag->frame_integrity);
        break;
    default: break;
    }
}

static void draw(void)
{
    if (!dirty || console_display_busy() || console_render_busy() || console_sd_job()==CONSOLE_SD_COMBINED) return;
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
        gfx_text(s,8,9,page==PAGE_COUNT?"PORTABLE CONSOLE":labels[page],2,accent);
        if (page==PAGE_COUNT) draw_menu(s);
        else draw_page(s);
        if (page!=PAGE_COUNT && page!=INPUT && !consent.presses) {
            gfx_text(s,8,224,storage_error_name((StorageResult)diag->storage_result),1,accent);
            gfx_text(s,236,224,"B: BACK",1,ink);
        }
    }
    if (page==GRAPHICS) console_dma_banner(frame,(GfxRect){16,81,45,67},0xf800);
    else console_present(frame);
    dirty=false;
}

static void to_menu(void)
{
    if (page==BROWSER) console_browser_close();
    if (page==RGB) console_led(RGB_B);
    page=PAGE_COUNT;
}

static void handle(InputEvent event)
{
    if (event.type!=BUTTON_PRESS && event.type!=BUTTON_REPEAT) return;
    unsigned key=event.button;
    if (event.type==BUTTON_REPEAT && key!=BUTTON_DOWN && key!=BUTTON_UP) return;
    ConsoleSdJob job=console_sd_job();
    if (job!=CONSOLE_SD_IDLE) {
        if (key==BUTTON_B) console_sd_stop();
        dirty=true;
        return;
    }
    if (consent.presses) {
        if (key==BUTTON_A && console_write_confirm(&consent,event.type==BUTTON_PRESS))
            (void)console_sd_begin_write();
        if (key==BUTTON_B) consent.presses=0;
    } else if (page==INPUT) {
        const uint32_t exit=(1U<<BUTTON_START)|(1U<<BUTTON_SELECT);
        if ((console_input().stable&exit)==exit) to_menu();
    } else if (page==PAGE_COUNT) {
        if (key==BUTTON_UP) menu=(menu+PAGE_COUNT-1U)%PAGE_COUNT;
        if (key==BUTTON_DOWN) menu=(menu+1U)%PAGE_COUNT;
        if (key==BUTTON_A) {
            page=menu;
            if (page==BROWSER) (void)console_browser_open();
            if (page==RGB) console_led(colors[color]);
        }
    } else if (key==BUTTON_B) to_menu();
    else if (page==DISPLAY && (key==BUTTON_LEFT || key==BUTTON_RIGHT)) {
        unsigned n=sizeof patterns/sizeof *patterns;
        pattern=(pattern+(key==BUTTON_LEFT?n-1U:1U))%n;
    } else if (page==RGB && (key==BUTTON_LEFT || key==BUTTON_RIGHT)) {
        color=(color+(key==BUTTON_LEFT?7U:1U))%8U;
        console_led(colors[color]);
    } else if (page==CARD) {
        if (key==BUTTON_A) { volume=(StorageVolume){0}; (void)console_sd_mount(); }
        if (key==BUTTON_RIGHT) (void)console_sd_scan(&volume);
    } else if (page==BROWSER) {
        if (key==BUTTON_DOWN) (void)console_browser_next();
        if (key==BUTTON_UP) (void)console_browser_open();
        if (key==BUTTON_LEFT) (void)console_browser_parent();
        if (key==BUTTON_A) (void)console_browser_select();
    } else if (page==BENCH) {
        if (key==BUTTON_A) (void)console_sd_begin_read(false);
        if (key==BUTTON_RIGHT) consent.presses=1;
    } else if (page==COMBINED && key==BUTTON_A) (void)console_sd_begin_read(true);
    diag->stage=page==PAGE_COUNT?0:page+1U;
    dirty=true;
}

void bringup_main(void)
{
    console_platform_start();
    console_sd_init();
    uint32_t published=0;
    for (;;) {
        console_display_poll();
        InputEvent event;
        if (console_event(&event)) handle(event);
        if (page==INPUT) {
            const uint32_t mask=console_input().stable;
            if (mask!=last_input_mask) { last_input_mask=mask; dirty=true; }
        }
        if (console_sd_step()) dirty=true;
        if (console_ms()-published>=75U) {
            console_platform_publish();
            published=console_ms();
        }
        draw();
        if (mount_pending && !console_display_busy()) {
            mount_pending=false;
            (void)console_sd_mount();
            dirty=true;
        }
    }
}
