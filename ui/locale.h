#ifndef XMB_LOCALE_H
#define XMB_LOCALE_H
#include "graphics.h"
const char *xmb_translate(unsigned lang,const char *english);
size_t xmb_text_width(const char *text);
void xmb_draw_text(GfxSurface *s,int x,int y,const char *text,unsigned scale,
                   unsigned max_glyphs,uint32_t color);
void xmb_draw_tiny(GfxSurface *s,int x,int y,const char *p,unsigned limit,uint32_t color);
void xmb_dim(GfxSurface *s,GfxRect r);
#endif
