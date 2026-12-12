#ifndef XMB_MEDIA_H
#define XMB_MEDIA_H
#include "xmb.h"

enum { XMB_PHOTO_ROWS=8, XMB_PHOTO_WIDTH=320, XMB_PHOTO_HEIGHT=194, XMB_WALL_HEIGHT=240, XMB_WALL_BYTES=320*240*2, XMB_PHOTO_UNDERLAY_BYTES=43168, XMB_BMP_MAX_WIDTH=2048 };
typedef struct {
    uint32_t offset, stride;
    uint16_t width, height, out_width, out_height, crop_x, crop_y, crop_w, crop_h;
    uint8_t bytes_per_pixel;
    bool bottom_up;
} XmbBitmap;

typedef struct {
    unsigned width, height, first, rows;
    uint16_t pixels[XMB_PHOTO_ROWS][XMB_PHOTO_WIDTH];
} XmbPhotoStrip;

bool xmb_bitmap_parse(XmbBitmap *bmp,const uint8_t *header,size_t size,uint32_t file_size);
bool xmb_media_visible(unsigned category,const StorageEntry *entry);
int xmb_name_compare(const char *a,const char *b);
void xmb_bitmap_cover(XmbBitmap *bmp);
uint32_t xmb_bitmap_row(const XmbBitmap *bmp,unsigned row);
void xmb_bitmap_scale_row(const XmbBitmap *bmp,uint16_t *out,const uint8_t *src);
XmbMessage xmb_music_play(const char *path);
const char *xmb_media_suffix(const char *name);
#endif
