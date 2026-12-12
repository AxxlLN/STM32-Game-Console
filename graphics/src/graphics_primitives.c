#include "graphics.h"
#include "font_ascii.inc"
#include <limits.h>

static int32_t saturated(int64_t v)
{
    return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)v;
}

void gfx_pixel(GfxSurface *s, int32_t x, int32_t y, uint32_t color)
{
    if (!s || x < 0 || y < 0 || x >= s->width || y >= s->height) return;
    if (s->landscape) gfx_store(s, s->height - 1U - y, x, color);
    else gfx_store(s, x, y, color);
}

static unsigned region(const GfxSurface *s, int64_t x, int64_t y)
{
    return (x < 0 ? 1U : x >= s->width ? 2U : 0U) | (y < 0 ? 4U : y >= s->height ? 8U : 0U);
}

static int64_t scale_delta(int64_t a, int64_t b, int64_t c)
{
    uint64_t x = a < 0 ? -a : a, y = b < 0 ? -b : b, z = c < 0 ? -c : c;
    int64_t result = (int64_t)(x * y / z);
    return ((a < 0) ^ (b < 0) ^ (c < 0)) ? -result : result;
}

void gfx_line(GfxSurface *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color)
{
    if (!s || !s->width || !s->height) return;
    int64_t x = x0, y = y0, u = x1, v = y1;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned a = region(s, x, y), b = region(s, u, v);
        if (a & b) return;
        if (!(a | b)) {
            int32_t dx = x < u ? u - x : x - u, dy = y < v ? y - v : v - y;
            int32_t ex = x < u ? 1 : -1, ey = y < v ? 1 : -1, err = dx + dy;
            for (;;) {
                gfx_pixel(s, x, y, color);
                if (x == u && y == v) return;
                int32_t twice = 2 * err;
                if (twice >= dy) { err += dy; x += ex; }
                if (twice <= dx) { err += dx; y += ey; }
            }
        }
        if (!a) { int64_t t = x; x = u; u = t; t = y; y = v; v = t; a = b; }
        if (a & 12U) {
            int64_t edge = a & 4U ? 0 : s->height - 1;
            x += scale_delta(u - x, edge - y, v - y);
            y = edge;
        } else {
            int64_t edge = a & 1U ? 0 : s->width - 1;
            y += scale_delta(v - y, edge - x, u - x);
            x = edge;
        }
    }
}

void gfx_rect(GfxSurface *s, GfxRect r, uint32_t color, bool filled)
{
    if (!s || r.w <= 0 || r.h <= 0) return;
    if (filled) {
        GfxOp o;
        if (gfx_prepare(&o, GFX_FILL, s, r, 0, r, 0, r, color)) (void)gfx_cpu(&o);
        return;
    }
    int32_t right = saturated((int64_t)r.x + r.w - 1), bottom = saturated((int64_t)r.y + r.h - 1);
    gfx_line(s, r.x, r.y, right, r.y, color);
    gfx_line(s, r.x, bottom, right, bottom, color);
    gfx_line(s, r.x, r.y, r.x, bottom, color);
    gfx_line(s, right, r.y, right, bottom, color);
}

void gfx_clear(GfxSurface *s, uint32_t color)
{
    if (s) gfx_rect(s, (GfxRect){0, 0, s->width, s->height}, color, true);
}

static uint32_t root(uint64_t value)
{
    uint64_t bit = UINT64_C(1) << 62, out = 0;
    while (bit > value) bit >>= 2;
    while (bit) {
        if (value >= out + bit) { value -= out + bit; out = (out >> 1) + bit; }
        else out >>= 1;
        bit >>= 2;
    }
    return out;
}

void gfx_circle(GfxSurface *s, int32_t x, int32_t y, int32_t radius, uint32_t color, bool filled)
{
    if (!s || radius < 0) return;
    uint64_t r2 = (uint64_t)radius * radius;
    for (unsigned row = 0; row < s->height; ++row) {
        int64_t dy = (int64_t)row - y;
        if (dy < -radius || dy > radius) continue;
        int64_t dx = root(r2 - (uint64_t)(dy * dy));
        int32_t l = saturated((int64_t)x - dx), r = saturated((int64_t)x + dx);
        if (filled) gfx_line(s, l, row, r, row, color);
        else { gfx_pixel(s, l, row, color); gfx_pixel(s, r, row, color); }
    }
    if (filled) return;
    for (unsigned col = 0; col < s->width; ++col) {
        int64_t dx = (int64_t)col - x;
        if (dx < -radius || dx > radius) continue;
        int64_t dy = root(r2 - (uint64_t)(dx * dx));
        gfx_pixel(s, col, saturated((int64_t)y - dy), color);
        gfx_pixel(s, col, saturated((int64_t)y + dy), color);
    }
}

GfxResult gfx_bitmap(GfxSurface *s, int32_t x, int32_t y, const GfxSurface *image, bool alpha)
{
    if (!s || !image) return GFX_INVALID;
    GfxRect from = {0, 0, image->width, image->height}, to = {x, y, from.w, from.h};
    GfxOp op;
    return gfx_prepare(&op, alpha ? GFX_BLEND : GFX_CONVERT, s, to, image, from, s, to, 0) ?
           gfx_cpu(&op) : GFX_INVALID;
}

void gfx_text(GfxSurface *s, int32_t x, int32_t y, const char *text, unsigned scale, uint32_t color)
{
    if (!s || !text || !scale || scale > 32) return;
    int64_t px = x, py = y;
    const unsigned advance = 8U * scale;
    while (*text && py < s->height) {
        unsigned ch = (uint8_t)*text++;
        if (ch == '\n') { px = x; py += advance; continue; }
        if (px != x && px + advance > s->width) { px = x; py += advance; }
        if (px + advance > 0 && py + advance > 0) {
            const uint8_t *glyph = font_ascii[(ch >= 32 && ch <= 126 ? ch : '?') - 32];
            for (unsigned r = 0; r < 8; ++r)
                for (unsigned c = 0; c < 8; ++c)
                    if (glyph[r] & (1U << c))
                        gfx_rect(s, (GfxRect){saturated(px + c * scale), saturated(py + r * scale),
                                             scale, scale}, color, true);
        }
        px += advance;
    }
}
