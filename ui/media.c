#include "media.h"
#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}

bool xmb_bitmap_parse(XmbBitmap *bmp,const uint8_t *p,size_t n,uint32_t bytes)
{
    if (!bmp || !p || n<54 || p[0]!='B' || p[1]!='M') return false;
    uint32_t dib=le32(p+14), start=le32(p+10), w=le32(p+18), h=le32(p+22);
    uint32_t encoding=le32(p+30), bpp=(uint32_t)p[28]|(uint32_t)p[29]<<8;
    bool bottom=(h>>31)==0;
    if (!bottom) h=0U-h;
    if ((dib!=40 && dib!=52 && dib!=56 && dib!=108 && dib!=124) || start<14U+dib || !w || w>XMB_BMP_MAX_WIDTH || !h || h>4096 ||
        p[26]!=1 || p[27] || start>bytes) return false;
    if (bpp==16 && encoding==3) {
        if (n<66 || start<66 || le32(p+54)!=0xf800 || le32(p+58)!=0x07e0 || le32(p+62)!=31) return false;
    } else if (bpp!=24 || encoding) return false;
    uint32_t stride=(w*(bpp/8)+3U)&~3U;
    if (h>(bytes-start)/stride) return false;
    unsigned out_w=XMB_PHOTO_WIDTH, out_h=XMB_PHOTO_HEIGHT;
    if (w*out_h>h*out_w) out_h=h*out_w/w;
    else out_w=w*out_h/h;
    *bmp=(XmbBitmap){.offset=start,.stride=stride,.width=w,.height=h,
        .out_width=out_w?out_w:1,.out_height=out_h?out_h:1,.crop_w=w,.crop_h=h,
        .bytes_per_pixel=bpp/8,.bottom_up=bottom};
    return true;
}

void xmb_bitmap_cover(XmbBitmap *bmp)
{
    unsigned w=bmp->width, h=bmp->height;
    if (w*XMB_WALL_HEIGHT>h*XMB_PHOTO_WIDTH) w=h*XMB_PHOTO_WIDTH/XMB_WALL_HEIGHT;
    else h=w*XMB_WALL_HEIGHT/XMB_PHOTO_WIDTH;
    bmp->crop_w=w?w:1;
    bmp->crop_h=h?h:1;
    bmp->crop_x=(bmp->width-bmp->crop_w)/2U;
    bmp->crop_y=(bmp->height-bmp->crop_h)/2U;
    bmp->out_width=XMB_PHOTO_WIDTH;
    bmp->out_height=XMB_WALL_HEIGHT;
}

uint32_t xmb_bitmap_row(const XmbBitmap *bmp,unsigned y)
{
    unsigned row=bmp->crop_y+y*bmp->crop_h/bmp->out_height;
    return bmp->offset+(bmp->bottom_up?bmp->height-1U-row:row)*bmp->stride;
}

void xmb_bitmap_scale_row(const XmbBitmap *bmp,uint16_t *out,const uint8_t *src)
{
    for (unsigned x=0;x<bmp->out_width;++x) {
        const uint8_t *p=src+(bmp->crop_x+x*bmp->crop_w/bmp->out_width)*bmp->bytes_per_pixel;
        out[x]=bmp->bytes_per_pixel==2?(uint16_t)(p[0]|p[1]<<8):
            (uint16_t)((p[2]&0xf8U)<<8|(p[1]&0xfcU)<<3|p[0]>>3);
    }
}

static unsigned lower(unsigned ch) { return ch>='A' && ch<='Z'?ch+32U:ch; }

int xmb_name_compare(const char *a,const char *b)
{
    for (unsigned i=0;;++i) {
        unsigned x=lower((uint8_t)a[i]), y=lower((uint8_t)b[i]);
        if (x!=y) return x<y?-1:1;
        if (!x) return strcmp(a,b);
    }
}

const char *xmb_media_suffix(const char *name)
{
    const char *dot=strrchr(name,'.');
    return dot?dot+1:"";
}

static bool extension(const char *s,const char *value)
{
    while (*s && lower((uint8_t)*s)==(uint8_t)*value) { ++s; ++value; }
    return !*s && !*value;
}

bool xmb_media_visible(unsigned category,const StorageEntry *e)
{
    if (e->directory) return strcmp(e->name,".") && strcmp(e->name,"..");
    const char *s=xmb_media_suffix(e->name);
    if (category==XMB_GAME) return false;
    if (category==XMB_PHOTO) return extension(s,"bmp") || extension(s,"jpg") ||
                                    extension(s,"jpeg") || extension(s,"png");
    if (category==XMB_MUSIC) return extension(s,"wav") || extension(s,"mp3") ||
                                     extension(s,"ogg") || extension(s,"flac") ||
                                     extension(s,"aac") || extension(s,"m4a");
    return category==XMB_SETTINGS && strncmp(e->name,".xmb-",5);
}

XmbMessage xmb_music_play(const char *path)
{
    return path && *path?XMB_AUDIO_OFF:XMB_READ_ERROR;
}
