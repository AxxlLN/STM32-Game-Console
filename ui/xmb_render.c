#include "xmb_render.h"
#include "locale.h"
#include "media.h"
#include <string.h>

static const uint32_t white=0xffffffffU, secondary=0xffb8d1ebU, inactive=0xff718399U;
static unsigned language, theme;
static uint32_t highlight;
static bool text_shadow;
static const uint32_t waves=0xffb6e6ffU, bar=0xff06182cU, ready=0xff6be0a0U;
static const char *const categories[]={"Settings","Photo","Music","Game","System"};
static const char *const messages[]={
    "", "Storage is busy. Try again.", "No SD card is available.", "Unable to mount the SD card.",
    "Unable to read from the SD card.", "No games found under /games.", "Invalid or unsupported game metadata.",
    "Game requires Game SDK v1.", "This feature is unavailable.",
    "A: Refresh storage   B: Back", "Restart the console?", "The listing reached its entry limit.", "Select a game first.",
    "Unsupported or damaged BMP.", "Audio hardware unavailable.",
    "RTC is unavailable.", "Settings could not be saved.", "Set as Wallpaper",
    "Saved settings could not be loaded.", "Saving settings...",
    "Invalid or incompatible game ELF.", "Game exceeds available memory.", "Game stopped with an error."
};

enum { ICON_FOLDER=5, ICON_FILE };

static void data_text(GfxSurface *s,int x,int y,const char *value,unsigned limit,uint32_t color)
{
    if (text_shadow) xmb_draw_text(s,x+1,y+1,value,1,limit,0xff080b13U);
    xmb_draw_text(s,x,y,value,1,limit,color);
}

static void text(GfxSurface *s,int x,int y,const char *value,unsigned limit,uint32_t color)
{
    data_text(s,x,y,xmb_translate(language,value),limit,color);
}

static void center(GfxSurface *s,int x,int y,const char *value,uint32_t color)
{
    const char *label=xmb_translate(language,value);
    size_t width=xmb_text_width(label);
    if (width>37) width=37;
    data_text(s,x-(int)width*4,y,label,(unsigned)width,color);
}

static void number(GfxSurface *s,int x,int y,const char *label,uint32_t value,const char *unit)
{
    char line[39], digits[10];
    unsigned i=0,n=0;
    while (*label && i<18) line[i++]=*label++;
    do { digits[n++]=(char)('0'+value%10U); value/=10U; } while (value);
    while (n) line[i++]=digits[--n];
    while (*unit && i+1<sizeof line) line[i++]=*unit++;
    line[i]=0;
    text(s,x,y,line,37,secondary);
}

static void gamepad(GfxSurface *s,int x,int y,uint32_t c)
{
    gfx_line(s,x-13,y-8,x+13,y-8,c);
    gfx_line(s,x-13,y-8,x-19,y+8,c);
    gfx_line(s,x+13,y-8,x+19,y+8,c);
    gfx_line(s,x-19,y+8,x-13,y+12,c);
    gfx_line(s,x+19,y+8,x+13,y+12,c);
    gfx_line(s,x-13,y+12,x-7,y+5,c);
    gfx_line(s,x+13,y+12,x+7,y+5,c);
    gfx_line(s,x-7,y+5,x+7,y+5,c);
    gfx_line(s,x-12,y-1,x-4,y-1,c);
    gfx_line(s,x-8,y-5,x-8,y+3,c);
    gfx_pixel(s,x+7,y+1,c);
    gfx_pixel(s,x+12,y-3,c);
}

static void icon(GfxSurface *s,unsigned type,int x,int y,uint32_t c)
{
    if (type==XMB_GAME) { gamepad(s,x,y,c); return; }
    if (type==XMB_SETTINGS) {
        gfx_circle(s,x,y,11,c,false);
        gfx_circle(s,x,y,4,c,false);
        gfx_line(s,x-15,y,x-11,y,c);
        gfx_line(s,x+11,y,x+15,y,c);
        gfx_line(s,x,y-15,x,y-11,c);
        gfx_line(s,x,y+11,x,y+15,c);
    } else if (type==XMB_MUSIC) {
        gfx_line(s,x-5,y+7,x-5,y-11,c);
        gfx_line(s,x+11,y+3,x+11,y-15,c);
        gfx_line(s,x-5,y-11,x+11,y-15,c);
        gfx_circle(s,x-9,y+8,4,c,false);
        gfx_circle(s,x+7,y+4,4,c,false);
    } else if (type==ICON_FOLDER) {
        gfx_rect(s,(GfxRect){x-8,y-4,17,11},c,false);
        gfx_line(s,x-8,y-5,x-8,y-7,c);
        gfx_line(s,x-8,y-7,x-1,y-7,c);
        gfx_line(s,x-1,y-7,x+2,y-4,c);
    } else if (type==ICON_FILE) {
        gfx_rect(s,(GfxRect){x-5,y-7,11,14},c,false);
        gfx_line(s,x-3,y,x+3,y,c);
        gfx_line(s,x-3,y+3,x+3,y+3,c);
    } else {
        gfx_rect(s,(GfxRect){x-15,y-11,31,23},c,false);
        if (type==XMB_PHOTO) {
            gfx_circle(s,x+8,y-5,2,c,false);
            gfx_line(s,x-14,y+9,x-4,y-3,c);
            gfx_line(s,x-4,y-3,x+7,y+9,c);
        } else {
            gfx_line(s,x-10,y-4,x+10,y-4,c);
            gfx_line(s,x-7,y+1,x+7,y+1,c);
            gfx_line(s,x-3,y+12,x-3,y+15,c);
            gfx_line(s,x-8,y+15,x+8,y+15,c);
        }
    }
}

static uint32_t ocean(unsigned y)
{
    const uint32_t *p=xmb_palette[theme<XMB_THEME_COUNT?theme:0];
    uint32_t a=y<120?p[0]:p[1], b=y<120?p[1]:p[2];
    unsigned weight=y<120?y:y-120;
    uint32_t result=0xff000000U;
    for (unsigned shift=0;shift<=16;shift+=8)
        result|=(((a>>shift&255U)*(120U-weight)+(b>>shift&255U)*weight)/120U)<<shift;
    return result;
}

static uint16_t wire_color(unsigned y)
{
    uint16_t color=gfx_rgb565(ocean(y));
    return (uint16_t)(color<<8)|(color>>8);
}

static uint32_t wave_color(unsigned y,unsigned amount)
{
    uint32_t base=ocean(y), result=0xff000000U;
    for (unsigned shift=0;shift<=16;shift+=8)
        result|=((((base>>shift)&255U)*(256U-amount)+((waves>>shift)&255U)*amount)>>8)<<shift;
    return result;
}

static int ripple(unsigned phase)
{
    int t=(int)(phase&63U);
    if (t>31) t=63-t;
    return (t*(31-t))/31-4;
}

static void background(GfxSurface *s,uint32_t now,bool animated)
{
    /* Landscape is transmitted in native portrait order. Each row reuses the column of colors. */
    uint32_t gradient[120];
    for (unsigned i=0;i<120;++i) gradient[i]=wire_color(239U-i*2U)|(uint32_t)wire_color(238U-i*2U)<<16;
    for (unsigned x=0;x<320;++x)
        __builtin_memcpy(gfx_native_pixel(s,0,x),gradient,sizeof gradient);
    for (unsigned layer=0;layer<3;++layer) {
        int last=174+(int)layer*11+ripple((animated?now/36U:0U)+layer*11U);
        uint32_t tint=wave_color(174U+layer*11U,layer==1?55:31);
        for (int x=8;x<=320;x+=8) {
            int y=174+(int)layer*11+ripple((animated?now/36U:0U)+(unsigned)x/4U+layer*11U);
            gfx_line(s,x-8,last,x,y,tint);
            last=y;
        }
    }
}

static void battery_badge(GfxSurface *s,BatteryReading reading)
{
    bool known=reading.status==BATTERY_ESTIMATE;
    char percent[6]="--%";
    unsigned charge=reading.percent<=100U?reading.percent:100U;
    if (known) {
        /* The tilde marks an estimated state of charge. */
        unsigned i=0;
        percent[i++]='~';
        if (charge==100U) percent[i++]='1';
        if (charge>=10U) percent[i++]=(char)('0'+charge/10U%10U);
        percent[i++]=(char)('0'+charge%10U);
        percent[i++]='%';
        percent[i]='\0';
    }
    int x=297-(int)xmb_text_width(percent)*6;
    xmb_draw_tiny(s,x+1,10,percent,5,0xff080b13U);
    xmb_draw_tiny(s,x,9,percent,5,white);
    gfx_rect(s,(GfxRect){298,8,17,10},0xff080b13U,true);
    gfx_rect(s,(GfxRect){298,8,17,10},white,false);
    gfx_rect(s,(GfxRect){315,11,2,4},white,true);
    unsigned fill=(charge*13U+99U)/100U;
    uint32_t tint=charge<=10U?0xffff7777U:charge<=20U?0xffffd969U:ready;
    if (known && fill) gfx_rect(s,(GfxRect){300,10,fill,6},tint,true);
}

static void bars(GfxSurface *s,const XmbView *v,const char *hint)
{
    char time[10];
    xmb_time_text(time,v->clock,v->clock_valid,v->prefs.hour12);
    int x=v->prefs.clock_left?11:265-(int)xmb_text_width(time)*8;
    bool previous=text_shadow;
    text_shadow=true;
    data_text(s,x,8,time,10,white);
    text(s,182,8,"SD",2,v->mounted?ready:secondary);
    battery_badge(s,v->battery);
    if (v->battery_toast) {
        const char *notice=xmb_translate(language,v->battery_toast==BATTERY_NOTICE_CRITICAL?
                                        "Critical battery":"Low battery");
        int left=308-(int)xmb_text_width(notice)*6;
        xmb_draw_tiny(s,left+1,218,notice,37,0xff080b13U);
        xmb_draw_tiny(s,left,217,notice,37,v->battery_toast==BATTERY_NOTICE_CRITICAL?
                      0xffff8888U:0xffffd969U);
    }
    text(s,11,225,hint,37,white);
    text_shadow=previous;
}

void xmb_photo_underlay(GfxSurface *s,uint8_t *memory,bool save)
{
    /* Only the part of the overlay intersecting the image, excluding chrome. */
    enum { WIDTH=166, HEIGHT=130 };
    _Static_assert(WIDTH*HEIGHT*2<=XMB_PHOTO_UNDERLAY_BYTES,"photo overlay reserve");
    GfxRect r=gfx_native_rect(s,(GfxRect){6,23,WIDTH,HEIGHT});
    for (int y=0;y<r.h;++y) {
        uint8_t *line=gfx_native_pixel(s,r.x,r.y+y);
        if (save) memcpy(memory,line,2U*(unsigned)r.w);
        else memcpy(line,memory,2U*(unsigned)r.w);
        memory+=2U*(unsigned)r.w;
    }
}

void xmb_photo_chrome(GfxSurface *surface,const XmbView *view)
{
    language=view->prefs.language;
    /* These rows are outside the fitted image; restore its original backdrop. */
    gfx_rect(surface,(GfxRect){0,0,320,23},0xff02060aU,true);
    gfx_rect(surface,(GfxRect){0,217,320,23},0xff02060aU,true);
    bars(surface,view,"LEFT/RIGHT: Photo   B Back");
}

void xmb_photo_context(GfxSurface *s,const XmbView *v)
{
    gfx_rect(s,(GfxRect){6,34,166,34},bar,true);
    gfx_rect(s,(GfxRect){6,34,166,34},secondary,false);
    xmb_draw_tiny(s,11,41,xmb_translate(v->prefs.language,"Set as Wallpaper"),25,white);
    xmb_draw_tiny(s,11,54,xmb_translate(v->prefs.language,"A Preview   B Back"),25,secondary);
}

static void home(GfxSurface *s,const XmbState *x,const XmbView *v,uint32_t now)
{
    int opening=x->message?0:xmb_offset(&x->opening,now);
    int horizontal=xmb_offset(&x->horizontal,now);
    int vertical=xmb_offset(&x->vertical,now);
    unsigned cat=x->category, selected=x->selected[cat], count=xmb_item_count(x);
    for (unsigned i=0;i<XMB_CATEGORIES;++i) {
        int px=160+((int)i-(int)cat)*65+horizontal;
        if (px>-20 && px<340) {
            if (text_shadow) icon(s,i,px+1,66+opening,0xff080b13U);
            icon(s,i,px,65+opening,i==cat?highlight:inactive);
        }
    }
    center(s,160,93+opening,categories[cat],white);
    for (unsigned i=0;i<count;++i) {
        int y=145+((int)i-(int)selected)*34+vertical+opening;
        if (y<119 || y>207) continue;
        const char *label=xmb_item_label(cat,i);
        bool is_game=cat==XMB_GAME && i>0;
        if (is_game) label=v->catalog->games[i-1].manifest.name;
        uint32_t ink=i==selected?white:inactive;
        if (is_game) gamepad(s,160,y,ink);
        else icon(s,ICON_FOLDER,160,y,ink);
        if (is_game) data_text(s,189,y-5,label,15,ink);
        else text(s,189,y-5,label,15,ink);
        if (i==selected && (is_game || (cat==XMB_GAME && !i)))
            text(s,189,y+7,is_game?v->catalog->games[i-1].manifest.version:
                 v->loading?"Checking SD":!v->mounted?"No SD card":v->catalog->count?"Browse files":"No games found",15,secondary);
    }
    if (cat==XMB_GAME && v->catalog->limited) text(s,12,205,"Game catalog limit reached",37,secondary);
    bars(s,v,"A Open   B Back   SELECT Options");
}

static void boot(GfxSurface *s,const XmbView *v)
{
    static const char *const steps[]={"Graphics and scheduler ready","Checking the SD card","Loading saved settings"};
    gamepad(s,160,87,white);
    gfx_text(s,32,118,"PORTABLE CONSOLE",2,white);
    center(s,160,157,steps[v->boot_step<3?v->boot_step:2],secondary);
    gfx_rect(s,(GfxRect){80,180,160,4},inactive,false);
    gfx_rect(s,(GfxRect){81,181,(int)(v->boot_step+1U)*52,2},ready,true);
}

static void info(GfxSurface *s,const XmbView *v,int y)
{
    text(s,12,y,v->firmware,37,white);
    text(s,12,y+13,"STM32H750VBT6    320x240 RGB565",37,secondary);
    number(s,12,y+26,"CPU ",v->cpu_hz/1000000U," MHz");
    number(s,12,y+39,"LCD SPI ",v->lcd_hz/1000U," kHz");
    number(s,12,y+52,"SDMMC ",v->sd_hz/1000U," kHz");
    text(s,12,y+65,v->scheduler?"FreeRTOS V11.3.2 running":"Scheduler unavailable",37,secondary);
    text(s,12,y+78,v->mounted?(v->filesystem==32?"SD mounted - FAT32":"SD mounted - FAT16"):
         "SD unavailable",37,secondary);
    if (v->free_valid) number(s,12,y+91,"Free ",(uint32_t)(v->free_bytes>>20)," MiB");
    else text(s,12,y+91,"Free space unknown - SELECT to scan",37,secondary);
    BatteryReading battery=v->battery;
    text(s,12,y+104,"ADC",3,secondary);
    data_text(s,44,y+104,battery_adc_label(battery.adc_status),4,secondary);
    if (battery.status==BATTERY_ESTIMATE) {
        number(s,12,y+117,"BAT ",battery.filtered_mv," mV");
        number(s,150,y+117,"~",battery.percent,"%");
        number(s,12,y+130,"PA0 ",battery.input_mv," mV");
        number(s,150,y+130,"VDDA ",battery.vdda_mv," mV");
    } else text(s,12,y+117,"Battery unknown",37,secondary);
}

static void browser(GfxSurface *s,const XmbView *v,int y)
{
    text(s,12,y,v->path,37,white);
    if (v->loading) { text(s,12,y+28,"Reading directory...",37,secondary); return; }
    if (v->storage_error!=ST_OK) { text(s,12,y+28,"Directory unavailable",37,secondary); return; }
    const XmbDirectory *directory=v->directory;
    if (!directory->count) text(s,12,y+28,"Empty directory",37,secondary);
    for (unsigned i=0;i<directory->count;++i) {
        const StorageEntry *entry=&directory->entries[i];
        int row=y+21+(int)i*17;
        uint32_t color=i==v->cursor?white:inactive;
        if (i==v->cursor) gfx_line(s,11,row+11,308,row+11,secondary);
        icon(s,entry->directory?ICON_FOLDER:ICON_FILE,22,row+3,color);
        data_text(s,38,row,entry->name,entry->directory?32:21,color);
        if (!entry->directory) number(s,208,row,"",entry->size," B");
    }
    if (directory->more || v->offset) text(s,12,201,"L / R  Previous / Next page",36,secondary);
    if (directory->limited) text(s,12,201,"Directory limit reached",37,secondary);
}

static void game_info(GfxSurface *s,const XmbState *x,const XmbView *v,int y)
{
    const XmbGame *game=v->game?v->game:&v->catalog->games[x->selected[XMB_GAME]-1U];
    unsigned w,h,start,stride;
    bool bottom;
    if (xmb_bmp_valid(v->icon,v->icon_bytes,&w,&h,&start,&stride,&bottom)) {
        for (unsigned row=0;row<h;++row) {
            const uint8_t *p=v->icon+start+(bottom?h-1U-row:row)*stride;
            for (unsigned col=0;col<w;++col,p+=3)
                gfx_pixel(s,16+(int)col,y+(int)row,0xff000000U|(uint32_t)p[2]<<16|(uint32_t)p[1]<<8|p[0]);
        }
    } else gamepad(s,32,y+15,white);
    data_text(s,62,y+5,game->manifest.name,30,white);
    text(s,62,y+20,game->manifest.version,30,secondary);
    text(s,12,y+43,game->path,37,secondary);
    const char *description=game->manifest.description;
    if (!*description) description=xmb_translate(language,"No description");
    /* Break at UTF-8 character boundaries. */
    const char *at=description;
    for (unsigned line=0;*at && line<4;++line) {
        char row[149];
        unsigned len=0;
        for (unsigned glyph=0;*at && glyph<36;++glyph) {
            row[len++]=*at++;
            while (((uint8_t)*at&0xc0)==0x80 && len+1<sizeof row) row[len++]=*at++;
            if (len+4>=sizeof row) break;
        }
        row[len]=0;
        data_text(s,12,y+62+(int)line*12,row,36,secondary);
    }
    text(s,12,y+117,"A / START: Play",26,white);
}

static void option(GfxSurface *s,unsigned choice,unsigned index,int y,const char *label)
{
    if (choice==index) gfx_line(s,12,y+10,305,y+10,highlight);
    text(s,15,y,label,36,choice==index?white:inactive);
}

static void settings(GfxSurface *s,const XmbView *v,int y,bool developer)
{
    static const char *const themes[]={"Ocean","Crimson","Forest","Graphite"};
    static const char *const modes[]={"Off","Compact","Full"};
    if (developer) {
        text(s,12,y,"Developer Settings",37,white);
        option(s,v->choice,0,y+24,"Debug Overlay");
        text(s,200,y+24,modes[v->prefs.overlay],14,secondary);
        option(s,v->choice,1,y+44,"Hardware Diagnostics");
        option(s,v->choice,2,y+64,"System Information");
        bars(s,v,"A Toggle   B Back");
        return;
    }
    text(s,12,y,xmb_item_label(XMB_SETTINGS,v->setting),37,white);
    if (v->setting==XMB_SET_THEME) {
        static const char *const panels[]={"Interface Theme","System Wallpaper","Custom Wallpaper","Restore Default"};
        for (unsigned i=0;i<4;++i)
            option(s,v->choice,i,y+24+(int)i*19,v->theme_panel?themes[i]:panels[i]);
        bars(s,v,v->theme_panel==2?"A Preview   B Back":"A Open   B Back");
    } else if (v->setting==XMB_SET_LANGUAGE) {
        option(s,v->choice,0,y+24,"English");
        option(s,v->choice,1,y+44,"Russian");
        bars(s,v,"A Apply   B Back");
    } else if (v->setting==XMB_SET_CLOCK) {
        const XmbDate date=v->clock_field>=0?v->draft:v->clock;
        char date_text[11],time[10];
        xmb_date_text(date_text,date);
        xmb_time_text(time,date,v->clock_valid || v->clock_field>=0,v->prefs.hour12 && v->clock_field<0);
        if (v->clock_valid || v->clock_field>=0) data_text(s,20,y+27,date_text,12,white);
        else text(s,20,y+27,"Date/time has not been set",37,secondary);
        data_text(s,20,y+52,time,11,white);
        text(s,20,y+76,v->prefs.hour12?"12-hour":"24-hour",13,secondary);
        if (v->clock_field>=0) {
            static const int offsets[]={16,40,64,0,24};
            const int ix=v->clock_field;
            int x=20+offsets[ix], yline=y+(ix<3?37:62);
            gfx_line(s,x,yline,x+14,yline,white);
        }
        const char *position=v->prefs.clock_left?"Left":"Right";
        text(s,20,y+98,"Clock Position",20,secondary);
        text(s,195,y+98,position,14,white);
        if (v->clock_field<0) {
            static const int active[]={38,87,109};
            gfx_line(s,20,y+active[v->clock_choice],272,y+active[v->clock_choice],highlight);
        }
        bars(s,v,v->clock_field>=0?"A Next field   UP/DOWN Change":"UP/DOWN Select   A Change");
    } else if (v->setting==XMB_SET_DISPLAY) {
        text(s,12,y+23,"Resolution 320x240 RGB565",37,secondary);
        number(s,12,y+43,"LCD SPI ",v->lcd_hz/1000U," kHz");
        text(s,12,y+63,v->prefs.waves_off?"Wave animation off":"Wave animation on",37,secondary);
        text(s,12,y+83,"Brightness control unavailable",37,secondary);
        bars(s,v,"A Toggle   B Back");
    } else {
        text(s,12,y+23,"Reset application preferences?",37,secondary);
        bars(s,v,"A Reset   B Back");
    }
}

void xmb_paint(GfxSurface *s,const XmbState *x,const XmbView *v,uint32_t now)
{
    language=v->prefs.language;
    theme=v->preview_procedural?v->preview_system:v->prefs.wallpaper_system;
    unsigned accent=xmb_palette[v->prefs.theme<XMB_THEME_COUNT?v->prefs.theme:0][1];
    highlight=0xff000000U|(((accent&0xfefefeU)>>1)+0x7f7f7fU);
    text_shadow=v->wallpaper_visible;
    if (x->screen==XMB_PHOTO_VIEW) gfx_clear(s,0xff02060aU);
    else if (!v->wallpaper_visible) background(s,now,x->screen==XMB_HOME && !v->prefs.waves_off);
    int y=44+(x->message?0:xmb_offset(&x->opening,now));
    switch (x->screen) {
    case XMB_BOOT: boot(s,v); break;
    case XMB_HOME: home(s,x,v,now); break;
    case XMB_INFO: bars(s,v,"SELECT Free space   B Back"); info(s,v,y); break;
    case XMB_BROWSER: case XMB_MEDIA:
        bars(s,v,v->wallpaper_picker?"A Preview   B Back":"A Open   LEFT Parent   B Back");
        browser(s,v,y);
        break;
    case XMB_GAME_INFO: bars(s,v,"A Play   B Back"); game_info(s,x,v,y); break;
    case XMB_SETTINGS_VIEW: case XMB_DEVELOPER: settings(s,v,y,x->screen==XMB_DEVELOPER); break;
    case XMB_MUSIC_INFO:
        bars(s,v,x->category==XMB_MUSIC?"A: Playback unavailable   B Back":"B Back");
        data_text(s,12,y,v->media_item->name,37,white);
        text(s,12,y+23,"Format ",10,secondary);
        data_text(s,100,y+23,xmb_media_suffix(v->media_item->name),10,secondary);
        number(s,12,y+45,"Size ",v->media_item->size," B");
        if (x->category==XMB_MUSIC) text(s,12,y+68,"Audio hardware unavailable.",37,secondary);
        break;
    case XMB_WALL_PREVIEW:
        bars(s,v,"A Apply   B Cancel");
        center(s,160,48,v->wallpaper_wait?"Reading photo...":"Preview",white);
        break;
    case XMB_PHOTO_VIEW:
        xmb_photo_chrome(s,v);
        if (v->loading) center(s,160,111,"Reading photo...",secondary);
        break;
    default: break;
    }
    if (x->message>XMB_MESSAGE_NONE && x->message<=XMB_GAME_CALLBACK) {
        int top=116+xmb_offset(&x->opening,now);
        gfx_rect(s,(GfxRect){8,top,304,62},bar,true);
        gfx_rect(s,(GfxRect){8,top,304,62},inactive,false);
        const char *message=x->message==XMB_CONTEXT && x->screen==XMB_INFO?
            "Scan the card for free space?":messages[x->message];
        center(s,160,top+14,message,white);
        center(s,160,top+37,x->message==XMB_WALL_CONTEXT?(x->screen==XMB_MEDIA?"A Preview  RIGHT Refresh":"A Preview   B Back"):"A Confirm   B Back",secondary);
    }
}
