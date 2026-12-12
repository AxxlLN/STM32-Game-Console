#include "xmb.h"
#include <string.h>

typedef struct { const char *at,*end; } Json;

static void whitespace(Json *j)
{
    while (j->at!=j->end && (*j->at==' ' || *j->at=='\t' || *j->at=='\r' || *j->at=='\n')) ++j->at;
}

static bool take(Json *j,char ch)
{
    whitespace(j);
    if (j->at==j->end || *j->at!=ch) return false;
    ++j->at;
    return true;
}

static bool string(Json *j,char *dst,size_t capacity)
{
    if (!take(j,'"')) return false;
    size_t used=0;
    while (j->at!=j->end) {
        unsigned ch=(uint8_t)*j->at++;
        if (ch=='"') { dst[used]=0; return true; }
        if (ch=='\\') {
            if (j->at==j->end) return false;
            ch=(uint8_t)*j->at++;
            if (ch=='n' || ch=='r' || ch=='t') ch=' ';
            else if (ch!='"' && ch!='\\' && ch!='/') return false;
        }
        if (ch<32 || used+1==capacity) return false;
        dst[used++]=(char)ch;
    }
    return false;
}

static bool integer(Json *j,uint32_t *out)
{
    whitespace(j);
    if (j->at==j->end || *j->at<'0' || *j->at>'9') return false;
    if (*j->at=='0' && j->end-j->at>1 && j->at[1]>='0' && j->at[1]<='9') return false;
    uint32_t value=0;
    do {
        unsigned digit=(unsigned)(*j->at++-'0');
        if (value>(UINT32_MAX-digit)/10U) return false;
        value=value*10U+digit;
    } while (j->at!=j->end && *j->at>='0' && *j->at<='9');
    *out=value;
    return true;
}

static bool component(const char *name)
{
    if (!*name || !strcmp(name,".") || !strcmp(name,"..")) return false;
    for (;*name;++name)
        if ((uint8_t)*name<32 || strchr("/\\:\"*?<>|",*name)) return false;
    return true;
}

static bool extension(const char *name,const char *suffix)
{
    size_t n=strlen(name),s=strlen(suffix);
    if (n<=s) return false;
    for (size_t i=0;i<s;++i) {
        char c=name[n-s+i];
        if (c>='A' && c<='Z') c=(char)(c+('a'-'A'));
        if (c!=suffix[i]) return false;
    }
    return true;
}

bool xmb_join(char out[STORAGE_PATH],const char *directory,const char *name)
{
    if (!out || !directory || !name || *directory!='/' || !component(name)) return false;
    size_t a=strlen(directory), b=strlen(name);
    bool slash=directory[a-1]!='/';
    if (a>=STORAGE_PATH || b>=STORAGE_PATH-a-(size_t)slash) return false;
    memmove(out,directory,a);
    if (slash) out[a++]='/';
    memmove(out+a,name,b+1);
    return true;
}

bool xmb_manifest_parse(XmbManifest *out,const char *bytes,size_t length)
{
    if (!out || !bytes || !length || length>XMB_MANIFEST_BYTES) return false;
    Json j={bytes,bytes+length};
    XmbManifest value={.executable="game.elf"};
    char format[16]="elf";
    static const char *const keys[]={"name","version","description","executable","icon","format","sdk","arena_bytes"};
    char *const destinations[]={value.name,value.version,value.description,value.executable,value.icon,format};
    const size_t capacities[]={sizeof value.name,sizeof value.version,sizeof value.description,
        sizeof value.executable,sizeof value.icon,sizeof format};
    unsigned seen=0;
    if (!take(&j,'{')) return false;
    do {
        char key[16];
        if (!string(&j,key,sizeof key) || !take(&j,':')) return false;
        unsigned i=0;
        while (i<sizeof keys/sizeof *keys && strcmp(key,keys[i])) ++i;
        if (i==sizeof keys/sizeof *keys || (seen&(1U<<i))) return false;
        if (i<sizeof destinations/sizeof *destinations) {
            if (!string(&j,destinations[i],capacities[i])) return false;
        } else if (!integer(&j,i==6?&value.sdk:&value.arena_bytes)) return false;
        seen|=1U<<i;
    } while (take(&j,','));
    if (!take(&j,'}')) return false;
    whitespace(&j);
    if (j.at!=j.end || !value.name[0] || !value.version[0] ||
        strcmp(format,"elf") || !component(value.executable) || !extension(value.executable,".elf") ||
        (value.icon[0] && (!component(value.icon) || !extension(value.icon,".bmp")))) return false;
    *out=value;
    return true;
}

static uint32_t little32(const uint8_t *p)
{
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}

bool xmb_bmp_valid(const uint8_t *p,size_t count,unsigned *w,unsigned *h,
                   unsigned *offset,unsigned *stride,bool *bottom_up)
{
    if (!p || count<54 || p[0]!='B' || p[1]!='M' || little32(p+14)!=40 ||
        little32(p+28)!=24 || little32(p+30) || p[26]!=1 || p[27]) return false;
    uint32_t x=little32(p+18), y=little32(p+22), start=little32(p+10);
    bool bottom=(y>>31)==0;
    if (!bottom) y=0U-y;
    if (!x || x>32 || !y || y>32 || start<54 || start>count) return false;
    unsigned row=(x*3U+3U)&~3U;
    if (row*y>count-start) return false;
    *w=x; *h=y; *offset=start; *stride=row; *bottom_up=bottom;
    return true;
}
