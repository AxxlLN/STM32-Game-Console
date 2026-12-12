#include "preferences.h"
#include "storage.h"
#include <string.h>

const uint32_t xmb_palette[XMB_THEME_COUNT][3]={
    {0x07182f,0x154777,0x071d3b},{0x280c14,0x762e37,0x290c17},
    {0x081d17,0x24533d,0x09271d},{0x111216,0x42454d,0x18191e}
};

bool xmb_wallpaper_path_valid(const char *path)
{
    char canonical[STORAGE_PATH];
    if (!path || strncmp(path,"/pictures/",10) || storage_path(path,canonical)!=ST_OK ||
        strcmp(path,canonical)) return false;
    const char *dot=strrchr(path,'.');
    if (!dot || dot<=path+10 || strlen(dot)!=4) return false;
    return (dot[1]|32)=='b' && (dot[2]|32)=='m' && (dot[3]|32)=='p';
}

bool xmb_wallpaper_select(XmbPreferences *value,const char *path)
{
    if (!value || !xmb_wallpaper_path_valid(path)) return false;
    memmove(value->wallpaper_path,path,strlen(path)+1);
    value->wallpaper_custom=1;
    return true;
}

void xmb_wallpaper_default(XmbPreferences *value)
{
    value->wallpaper_system=0;
    value->wallpaper_custom=0;
    value->wallpaper_path[0]=0;
}

bool xmb_preferences_valid(const XmbPreferences *v)
{
    return v && v->theme<XMB_THEME_COUNT && v->language<XMB_LANG_COUNT && v->hour12<=1 &&
           v->overlay<XMB_OVERLAY_COUNT && v->waves_off<=1 && v->clock_left<=1 &&
           v->wallpaper_system<XMB_THEME_COUNT && v->wallpaper_custom<=1 &&
           (v->wallpaper_custom?(memchr(v->wallpaper_path,0,sizeof v->wallpaper_path) &&
            xmb_wallpaper_path_valid(v->wallpaper_path)):!v->wallpaper_path[0]);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}

static void put32(uint8_t *p,uint32_t value)
{
    for (unsigned i=0;i<4;++i) p[i]=(uint8_t)(value>>(8*i));
}

void xmb_preferences_pack(uint8_t p[XMB_PREF_BYTES],const XmbPreferences *v,uint32_t sequence)
{
    memset(p,0,XMB_PREF_BYTES);
    memcpy(p,"XMB\2",4);
    p[4]=v->theme; p[5]=v->language;
    p[6]=v->hour12|v->waves_off<<1|v->clock_left<<2;
    p[7]=v->overlay;
    put32(p+8,sequence);
    p[12]=v->wallpaper_system;
    p[13]=v->wallpaper_custom;
    memcpy(p+16,v->wallpaper_path,strlen(v->wallpaper_path)+1);
    put32(p+XMB_PREF_BYTES-4,storage_crc32(0,p,XMB_PREF_BYTES-4));
}

bool xmb_preferences_unpack(XmbPreferences *value,uint32_t *sequence,const uint8_t *p,size_t n)
{
    if (!value || !sequence || !p || (n!=XMB_PREF_BYTES && n!=XMB_PREF_V1_BYTES)) return false;
    bool old=n==XMB_PREF_V1_BYTES;
    if (memcmp(p,old?"XMB\1":"XMB\2",4) || p[6]>(old?3:7) ||
        get32(p+n-4)!=storage_crc32(0,p,n-4)) return false;
    XmbPreferences v={.theme=p[4],.language=p[5],.hour12=p[6]&1U,.overlay=p[7],
        .waves_off=(p[6]>>1)&1U,.clock_left=p[6]>>2,.wallpaper_system=old?p[4]:p[12],
        .wallpaper_custom=old?0:p[13]};
    if (!old) memcpy(v.wallpaper_path,p+16,sizeof v.wallpaper_path);
    if (!xmb_preferences_valid(&v)) return false;
    *value=v;
    *sequence=get32(p+8);
    return true;
}

bool xmb_sequence_after(uint32_t a,uint32_t b)
{
    uint32_t delta=a-b;
    return delta && delta<0x80000000U;
}

static unsigned days(unsigned year,unsigned month)
{
    static const uint8_t table[]={31,28,31,30,31,30,31,31,30,31,30,31};
    return month>=1 && month<=12 ? table[month-1]+(month==2 && year%4==0) : 0;
}

bool xmb_date_valid(XmbDate d)
{
    return d.year<=99 && d.month>=1 && d.month<=12 && d.day>=1 && d.day<=days(d.year,d.month) &&
           d.hour<24 && d.minute<60;
}

static bool bcd_valid(unsigned n) { return (n&15U)<10U && (n>>4)<10U; }
static unsigned unbcd(unsigned n) { return (n>>4)*10U+(n&15U); }

bool xmb_rtc_decode(XmbDate *date,uint32_t time,uint32_t day,bool hour12)
{
    if (!date || hour12 || (time&(1U<<22))) return false;
    unsigned yy=(day>>16)&255U, mm=(day>>8)&31U, dd=day&63U, hh=(time>>16)&63U, min=(time>>8)&127U;
    if (!bcd_valid(yy) || !bcd_valid(mm) || !bcd_valid(dd) || !bcd_valid(hh) || !bcd_valid(min)) return false;
    XmbDate d={unbcd(yy),unbcd(mm),unbcd(dd),unbcd(hh),unbcd(min)};
    if (!xmb_date_valid(d)) return false;
    *date=d;
    return true;
}

static uint8_t move(unsigned value,unsigned low,unsigned high,int direction)
{
    if (direction<0) return value<=low?high:value-1U;
    return value>=high?low:value+1U;
}

void xmb_date_change(XmbDate *d,unsigned field,int direction)
{
    switch (field) {
    case 0: d->year=move(d->year,0,99,direction); break;
    case 1: d->month=move(d->month,1,12,direction); break;
    case 2: d->day=move(d->day,1,days(d->year,d->month),direction); break;
    case 3: d->hour=move(d->hour,0,23,direction); break;
    case 4: d->minute=move(d->minute,0,59,direction); break;
    default: return;
    }
    unsigned limit=days(d->year,d->month);
    if (d->day>limit) d->day=limit;
}

static void digits(char *p,unsigned value)
{
    p[0]=(char)('0'+value/10U);
    p[1]=(char)('0'+value%10U);
}

void xmb_time_text(char out[10],XmbDate d,bool valid,bool hour12)
{
    memcpy(out,"--:--",6);
    if (!valid || !xmb_date_valid(d)) return;
    unsigned hour=d.hour;
    if (hour12) {
        hour=d.hour%12U;
        if (!hour) hour=12;
        out[5]=' '; out[6]=d.hour<12?'A':'P'; out[7]='M'; out[8]=0;
    }
    digits(out,hour);
    digits(out+3,d.minute);
}

void xmb_date_text(char out[11],XmbDate d)
{
    memcpy(out,"20XX-XX-XX",11);
    digits(out+2,d.year); digits(out+5,d.month); digits(out+8,d.day);
}
