#ifndef CONSOLE_GRAPHICS_H
#define CONSOLE_GRAPHICS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { GFX_RGB565, GFX_RGB565_WIRE, GFX_RGB888, GFX_ARGB8888, GFX_ARGB1555, GFX_ARGB4444 } GfxFormat;
typedef enum { GFX_OK, GFX_PENDING, GFX_BUSY, GFX_INVALID, GFX_UNSUPPORTED, GFX_TIMEOUT, GFX_FAULT } GfxResult;
typedef enum { GFX_FILL, GFX_COPY, GFX_CONVERT, GFX_BLEND } GfxMode;
typedef struct { int32_t x, y, w, h; } GfxRect;
typedef struct {
    uint8_t *pixels;
    size_t capacity, stride;
    uint16_t width, height; /* Logical dimensions. */
    GfxFormat format;
    bool *writable; /* NULL for unmanaged surfaces. */
    bool landscape; /* Rotate logical coordinates into native portrait storage. */
} GfxSurface;
typedef struct {
    GfxSurface dst, fg, bg;
    GfxRect target; /* Native rectangles after validation. */
    GfxRect source, background;
    uint32_t argb;
    GfxMode mode;
} GfxOp;

typedef struct {
    void *context;
    GfxResult (*start)(void *, const GfxOp *);
    GfxResult (*poll)(void *);
} GfxBackend;
typedef struct { GfxBackend backend; bool pending; bool *lease[3]; } GfxRenderer;

enum { GFX_DIRTY_MAX = 8 };
typedef struct { GfxRect rect[GFX_DIRTY_MAX]; unsigned count; bool full; } GfxDirty;
typedef enum { GFX_FREE, GFX_RENDERING, GFX_READY, GFX_TRANSMITTING } GfxOwner;
typedef struct { GfxSurface surface; GfxDirty dirty; GfxOwner owner; bool writable; } GfxFrame;
typedef struct {
    GfxFrame frame[2];
    int latest, transmitting;
    bool panel_valid;
} GfxFrames;
typedef struct {
    void *context;
    GfxResult (*start)(void *, const GfxSurface *, const GfxDirty *);
    GfxResult (*poll)(void *);
    uint32_t (*cycles)(void *);
} GfxTransport;

unsigned gfx_pixel_bytes(GfxFormat format);
bool gfx_surface(GfxSurface *out, void *pixels, size_t capacity, size_t stride,
                 unsigned width, unsigned height, GfxFormat format, bool landscape);
bool gfx_clip(const GfxSurface *s, GfxRect *r);
GfxRect gfx_native_rect(const GfxSurface *s, GfxRect r);
uint8_t *gfx_native_pixel(const GfxSurface *s, unsigned x, unsigned y);
uint16_t gfx_rgb565(uint32_t argb);
uint32_t gfx_color_at(const GfxSurface *s, unsigned x, unsigned y);
void gfx_store(const GfxSurface *s, unsigned x, unsigned y, uint32_t argb);
bool gfx_prepare(GfxOp *out, GfxMode mode, const GfxSurface *dst, GfxRect target,
                 const GfxSurface *fg, GfxRect source, const GfxSurface *bg,
                 GfxRect background, uint32_t argb);
bool gfx_operation_valid(const GfxOp *op);
bool gfx_overlap(const GfxSurface *a, GfxRect ar, const GfxSurface *b, GfxRect br);
GfxResult gfx_cpu(const GfxOp *op);
GfxResult gfx_submit(GfxRenderer *renderer, const GfxOp *op);
GfxResult gfx_poll(GfxRenderer *renderer);
void gfx_swap565(uint8_t *pixels, size_t bytes);

void gfx_pixel(GfxSurface *s, int32_t x, int32_t y, uint32_t argb);
void gfx_clear(GfxSurface *s, uint32_t argb);
void gfx_rect(GfxSurface *s, GfxRect r, uint32_t argb, bool filled);
void gfx_line(GfxSurface *s, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t argb);
void gfx_circle(GfxSurface *s, int32_t x, int32_t y, int32_t radius, uint32_t argb, bool filled);
GfxResult gfx_bitmap(GfxSurface *s, int32_t x, int32_t y, const GfxSurface *bitmap, bool blend);
void gfx_text(GfxSurface *s, int32_t x, int32_t y, const char *text, unsigned scale, uint32_t argb);

void gfx_dirty_add(GfxDirty *dirty, const GfxSurface *s, GfxRect r);
bool gfx_frames_init(GfxFrames *f, const GfxSurface *a, const GfxSurface *b);
GfxFrame *gfx_begin(GfxFrames *f, bool preserve);
GfxResult gfx_end(GfxFrames *f, GfxFrame *frame, const GfxRenderer *renderer);
GfxResult gfx_present(GfxFrames *f, const GfxTransport *t);
GfxResult gfx_present_poll(GfxFrames *f, const GfxTransport *t);
GfxResult gfx_present_wait(GfxFrames *f, const GfxTransport *t, uint32_t timeout_cycles);
#endif
