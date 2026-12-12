#include "graphics.h"

static bool native_valid(const GfxSurface *s, GfxRect r)
{
    GfxSurface verified;
    unsigned w = s->landscape ? s->height : s->width, h = s->landscape ? s->width : s->height;
    return gfx_surface(&verified, s->pixels, s->capacity, s->stride, s->width, s->height,
                       s->format, s->landscape) && r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 &&
           (unsigned)r.x < w && (unsigned)r.y < h && (unsigned)r.w <= w - r.x && (unsigned)r.h <= h - r.y;
}

static bool dimensions(const GfxSurface *dst, GfxRect dr, const GfxSurface *src, GfxRect sr)
{
    return native_valid(src, sr) &&
           (src->landscape == dst->landscape ? dr.w == sr.w && dr.h == sr.h : dr.w == sr.h && dr.h == sr.w);
}

bool gfx_operation_valid(const GfxOp *o)
{
    return o && (!o->dst.writable || *o->dst.writable) && (unsigned)o->mode <= GFX_BLEND && native_valid(&o->dst, o->target) &&
           (o->mode == GFX_FILL || dimensions(&o->dst, o->target, &o->fg, o->source)) &&
           (o->mode != GFX_COPY || o->dst.format == o->fg.format) &&
           (o->mode != GFX_BLEND || dimensions(&o->dst, o->target, &o->bg, o->background));
}

bool gfx_overlap(const GfxSurface *a, GfxRect ar, const GfxSurface *b, GfxRect br)
{
    uintptr_t x = (uintptr_t)gfx_native_pixel(a, ar.x, ar.y);
    uintptr_t y = (uintptr_t)gfx_native_pixel(b, br.x, br.y);
    uintptr_t xe = (uintptr_t)gfx_native_pixel(a, ar.x + ar.w, ar.y + ar.h - 1);
    uintptr_t ye = (uintptr_t)gfx_native_pixel(b, br.x + br.w, br.y + br.h - 1);
    return x < ye && y < xe;
}

static bool identical_view(const GfxSurface *a, GfxRect ar, const GfxSurface *b, GfxRect br)
{
    return a->stride == b->stride && a->format == b->format && a->landscape == b->landscape &&
           gfx_native_pixel(a, ar.x, ar.y) == gfx_native_pixel(b, br.x, br.y);
}

static uint32_t source_at(const GfxSurface *dst, const GfxSurface *src, GfxRect r, unsigned x, unsigned y)
{
    if (dst->landscape == src->landscape) return gfx_color_at(src, r.x + x, r.y + y);
    if (dst->landscape) return gfx_color_at(src, r.x + y, r.y + r.h - 1U - x);
    return gfx_color_at(src, r.x + r.w - 1U - y, r.y + x);
}

static uint32_t blend(uint32_t foreground, uint32_t background)
{
    unsigned a = foreground >> 24, b = background >> 24;
    unsigned wb = b - a * b / 255U, weight = a + wb;
    if (!weight) return 0;
    uint32_t out = weight << 24;
    for (unsigned sh = 0; sh < 24; sh += 8) {
        unsigned f = (foreground >> sh) & 255U, g = (background >> sh) & 255U;
        out |= ((f * a + g * wb) / weight) << sh;
    }
    return out;
}

GfxResult gfx_cpu(const GfxOp *o)
{
    if (!gfx_operation_valid(o)) return GFX_INVALID;
    GfxRect r = o->target, f = o->source, bg = o->background;
    if (o->mode != GFX_FILL && gfx_overlap(&o->dst, r, &o->fg, f) &&
        (o->mode != GFX_COPY || o->dst.stride != o->fg.stride ||
         o->dst.landscape != o->fg.landscape))
        return GFX_UNSUPPORTED;
    if (o->mode == GFX_BLEND && gfx_overlap(&o->dst, r, &o->bg, bg) &&
        !identical_view(&o->dst, r, &o->bg, bg))
        return GFX_UNSUPPORTED;

    if (o->mode == GFX_COPY && o->dst.landscape == o->fg.landscape) {
        uint8_t *dst = gfx_native_pixel(&o->dst, r.x, r.y);
        const uint8_t *src = gfx_native_pixel(&o->fg, f.x, f.y);
        bool reverse = (uintptr_t)dst > (uintptr_t)src && gfx_overlap(&o->dst, r, &o->fg, f);
        size_t bytes = (size_t)r.w * gfx_pixel_bytes(o->dst.format);
        for (int32_t n = 0; n < r.h; ++n) {
            unsigned y = reverse ? r.h - 1 - n : n;
            uint8_t *d = dst + y * o->dst.stride;
            const uint8_t *s = src + y * o->fg.stride;
            if (reverse) for (size_t i = bytes; i; --i) d[i - 1] = s[i - 1];
            else for (size_t i = 0; i < bytes; ++i) d[i] = s[i];
        }
        return GFX_OK;
    }

    for (int32_t y = 0; y < r.h; ++y)
        for (int32_t x = 0; x < r.w; ++x) {
            uint32_t pixel = o->mode == GFX_FILL ? o->argb : source_at(&o->dst, &o->fg, f, x, y);
            if (o->mode == GFX_BLEND) pixel = blend(pixel, source_at(&o->dst, &o->bg, bg, x, y));
            gfx_store(&o->dst, r.x + x, r.y + y, pixel);
        }
    return GFX_OK;
}

GfxResult gfx_submit(GfxRenderer *r, const GfxOp *o)
{
    if (!r) return GFX_INVALID;
    if (r->pending) return GFX_BUSY;
    if (!gfx_operation_valid(o)) return GFX_INVALID;
    GfxResult result = r->backend.start ? r->backend.start(r->backend.context, o) : GFX_UNSUPPORTED;
    if (result == GFX_UNSUPPORTED) return gfx_cpu(o);
    if (result == GFX_PENDING) {
        r->pending = true;
        bool *owners[] = {o->dst.writable, o->mode == GFX_FILL ? 0 : o->fg.writable,
                          o->mode == GFX_BLEND ? o->bg.writable : 0};
        for (unsigned i = 0; i < 3; ++i) {
            r->lease[i] = owners[i] && *owners[i] ? owners[i] : 0;
            if (r->lease[i]) *r->lease[i] = false;
        }
    }
    return result;
}

GfxResult gfx_poll(GfxRenderer *r)
{
    if (!r) return GFX_INVALID;
    if (!r->pending) return GFX_OK;
    GfxResult result = r->backend.poll ? r->backend.poll(r->backend.context) : GFX_FAULT;
    if (result != GFX_PENDING && result != GFX_BUSY) {
        r->pending = false;
        for (unsigned i = 0; i < 3; ++i) {
            if (r->lease[i]) *r->lease[i] = true;
            r->lease[i] = 0;
        }
    }
    return result;
}
