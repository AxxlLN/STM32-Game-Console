#include "graphics.h"

unsigned gfx_pixel_bytes(GfxFormat format)
{
    switch (format) {
    case GFX_RGB565: case GFX_RGB565_WIRE: case GFX_ARGB1555: case GFX_ARGB4444: return 2;
    case GFX_RGB888: return 3;
    case GFX_ARGB8888: return 4;
    default: return 0;
    }
}

bool gfx_surface(GfxSurface *out, void *pixels, size_t capacity, size_t stride,
                 unsigned width, unsigned height, GfxFormat format, bool landscape)
{
    unsigned bpp = gfx_pixel_bytes(format);
    unsigned rows = landscape ? width : height, cols = landscape ? height : width;
    if (!out || !pixels || !bpp || !width || !height || width > UINT16_MAX ||
        height > UINT16_MAX || stride < (size_t)cols * bpp || capacity / stride < rows ||
        capacity > UINTPTR_MAX - (uintptr_t)pixels)
        return false;
    *out = (GfxSurface){.pixels=pixels, .capacity=capacity, .stride=stride, .width=width, .height=height, .format=format, .landscape=landscape};
    return true;
}

bool gfx_clip(const GfxSurface *s, GfxRect *r)
{
    if (!s || !r || r->w <= 0 || r->h <= 0) return false;
    int64_t x1 = (int64_t)r->x + r->w, y1 = (int64_t)r->y + r->h;
    int32_t x = r->x < 0 ? 0 : r->x, y = r->y < 0 ? 0 : r->y;
    if (x1 > s->width) x1 = s->width;
    if (y1 > s->height) y1 = s->height;
    if (x1 <= x || y1 <= y) return false;
    *r = (GfxRect){x, y, (int32_t)x1 - x, (int32_t)y1 - y};
    return true;
}

GfxRect gfx_native_rect(const GfxSurface *s, GfxRect r)
{
    return s->landscape ? (GfxRect){s->height - r.y - r.h, r.x, r.h, r.w} : r;
}

uint8_t *gfx_native_pixel(const GfxSurface *s, unsigned x, unsigned y)
{
    return s->pixels + y * s->stride + x * gfx_pixel_bytes(s->format);
}

uint16_t gfx_rgb565(uint32_t argb)
{
    return (uint16_t)(((argb >> 8) & 0xf800U) | ((argb >> 5) & 0x07e0U) | ((argb >> 3) & 31U));
}

static unsigned expand5(unsigned v) { return v << 3 | v >> 2; }
static unsigned expand6(unsigned v) { return v << 2 | v >> 4; }

uint32_t gfx_color_at(const GfxSurface *s, unsigned x, unsigned y)
{
    const uint8_t *p = gfx_native_pixel(s, x, y);
    if (s->format == GFX_ARGB8888 || s->format == GFX_RGB888)
        return (uint32_t)(s->format == GFX_ARGB8888 ? p[3] : 255U) << 24 |
               (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
    unsigned v = s->format == GFX_RGB565_WIRE ? p[0] << 8 | p[1] : p[1] << 8 | p[0];
    if (s->format == GFX_ARGB4444)
        return (uint32_t)((v >> 12) * 17U) << 24 | ((v >> 8) & 15U) * 17U << 16 |
               ((v >> 4) & 15U) * 17U << 8 | (v & 15U) * 17U;
    if (s->format == GFX_ARGB1555)
        return (v & 0x8000U ? 0xff000000U : 0) |
               expand5((v >> 10) & 31U) << 16 | expand5((v >> 5) & 31U) << 8 | expand5(v & 31U);
    return 0xff000000U | expand5(v >> 11) << 16 | expand6((v >> 5) & 63U) << 8 | expand5(v & 31U);
}

void gfx_store(const GfxSurface *s, unsigned x, unsigned y, uint32_t argb)
{
    if (!s || (s->writable && !*s->writable)) return;
    uint8_t *p = gfx_native_pixel(s, x, y);
    if (s->format == GFX_ARGB8888 || s->format == GFX_RGB888) {
        p[0] = argb; p[1] = argb >> 8; p[2] = argb >> 16;
        if (s->format == GFX_ARGB8888) p[3] = argb >> 24;
        return;
    }
    unsigned v = gfx_rgb565(argb);
    if (s->format == GFX_ARGB1555)
        v = ((argb >> 16) & 0x8000U) | ((argb >> 9) & 0x7c00U) | ((argb >> 6) & 0x3e0U) | ((argb >> 3) & 31U);
    if (s->format == GFX_ARGB4444)
        v = ((argb >> 16) & 0xf000U) | ((argb >> 12) & 0xf00U) | ((argb >> 8) & 0xf0U) | ((argb >> 4) & 15U);
    p[0] = s->format == GFX_RGB565_WIRE ? v >> 8 : v;
    p[1] = s->format == GFX_RGB565_WIRE ? v : v >> 8;
}

void gfx_swap565(uint8_t *pixels, size_t bytes)
{
    for (size_t i = 0; i + 1 < bytes; i += 2) {
        uint8_t high = pixels[i + 1];
        pixels[i + 1] = pixels[i];
        pixels[i] = high;
    }
}

/* Clip in shared logical coordinates, so moving any edge also moves the other rects. */
bool gfx_prepare(GfxOp *out, GfxMode mode, const GfxSurface *dst, GfxRect target,
                 const GfxSurface *fg, GfxRect source, const GfxSurface *bg,
                 GfxRect background, uint32_t argb)
{
    if (!out || !dst || (dst->writable && !*dst->writable) || (unsigned)mode > GFX_BLEND || target.w <= 0 || target.h <= 0 ||
        (mode != GFX_FILL && !fg) || (mode == GFX_BLEND && !bg))
        return false;
    const GfxSurface *surfaces[] = {dst, mode == GFX_FILL ? 0 : fg, mode == GFX_BLEND ? bg : 0};
    GfxRect boxes[] = {target, source, background};
    int64_t x0 = 0, y0 = 0, x1 = target.w, y1 = target.h;
    for (unsigned i = 0; i < 3; ++i) {
        const GfxSurface *s = surfaces[i];
        GfxSurface verified;
        if (!s) continue;
        if (!gfx_surface(&verified, s->pixels, s->capacity, s->stride,
                         s->width, s->height, s->format, s->landscape)) return false;
        GfxRect r = boxes[i];
        if (i && (r.w <= 0 || r.h <= 0)) return false;
        if (r.w < x1) x1 = r.w;
        if (r.h < y1) y1 = r.h;
        if (-(int64_t)r.x > x0) x0 = -(int64_t)r.x;
        if (-(int64_t)r.y > y0) y0 = -(int64_t)r.y;
        if ((int64_t)s->width - r.x < x1) x1 = (int64_t)s->width - r.x;
        if ((int64_t)s->height - r.y < y1) y1 = (int64_t)s->height - r.y;
    }
    if (x1 <= x0 || y1 <= y0) return false;
    for (unsigned i = 0; i < 3; ++i)
        if (surfaces[i]) boxes[i] = (GfxRect){boxes[i].x + x0, boxes[i].y + y0, x1 - x0, y1 - y0};
    *out = (GfxOp){.dst = *dst, .target = gfx_native_rect(dst, boxes[0]), .argb = argb, .mode = mode};
    if (surfaces[1]) { out->fg = *fg; out->source = gfx_native_rect(fg, boxes[1]); }
    if (surfaces[2]) { out->bg = *bg; out->background = gfx_native_rect(bg, boxes[2]); }
    return true;
}
