#include "graphics.h"

static bool intersects(GfxRect a, GfxRect b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

void gfx_dirty_add(GfxDirty *d, const GfxSurface *s, GfxRect r)
{
    if (!d || d->full || !gfx_clip(s, &r)) return;
    for (unsigned i = 0; i < d->count;) {
        GfxRect p = d->rect[i];
        if (!intersects(r, p)) { ++i; continue; }
        int32_t right = r.x + r.w > p.x + p.w ? r.x + r.w : p.x + p.w;
        int32_t bottom = r.y + r.h > p.y + p.h ? r.y + r.h : p.y + p.h;
        if (p.x < r.x) r.x = p.x;
        if (p.y < r.y) r.y = p.y;
        r.w = right - r.x; r.h = bottom - r.y;
        d->rect[i] = d->rect[--d->count];
        i = 0; /* A merged bounding box can overlap a previously visited rect. */
    }
    if (d->count == GFX_DIRTY_MAX) { d->count = 0; d->full = true; }
    else d->rect[d->count++] = r;
}

bool gfx_frames_init(GfxFrames *f, const GfxSurface *a, const GfxSurface *b)
{
    GfxSurface checked;
    if (!f || !a || !b ||
        !gfx_surface(&checked, a->pixels, a->capacity, a->stride, a->width, a->height, a->format, a->landscape) ||
        !gfx_surface(&checked, b->pixels, b->capacity, b->stride, b->width, b->height, b->format, b->landscape) ||
        a->format != GFX_RGB565_WIRE || a->format != b->format || a->width != b->width ||
        a->height != b->height || a->landscape != b->landscape ||
        ((uintptr_t)a->pixels < (uintptr_t)b->pixels + b->capacity &&
         (uintptr_t)b->pixels < (uintptr_t)a->pixels + a->capacity))
        return false;
    *f = (GfxFrames){.frame = {{.surface = *a}, {.surface = *b}}, .latest = -1, .transmitting = -1};
    for (unsigned i = 0; i < 2; ++i) f->frame[i].surface.writable = &f->frame[i].writable;
    return true;
}

GfxFrame *gfx_begin(GfxFrames *f, bool preserve)
{
    if (!f) return 0;
    for (unsigned i = 0; i < 2; ++i)
        if (f->frame[i].owner == GFX_RENDERING || f->frame[i].owner == GFX_READY) return 0;
    for (int i = 0; i < 2; ++i) {
        GfxFrame *target = &f->frame[i];
        if (target->owner != GFX_FREE || f->latest == i) continue;
        bool copy = preserve && f->latest >= 0;
        GfxSurface *s = &target->surface;
        target->writable = true;
        if (copy) {
            GfxRect all = {0, 0, s->width, s->height};
            GfxOp op;
            if (!gfx_prepare(&op, GFX_COPY, s, all, &f->frame[f->latest].surface, all, 0, all, 0) ||
                gfx_cpu(&op) != GFX_OK) { target->writable = false; return 0; }
        }
        target->dirty = (GfxDirty){.full = !copy || !f->panel_valid};
        target->owner = GFX_RENDERING;
        return target;
    }
    return 0;
}

GfxResult gfx_end(GfxFrames *f, GfxFrame *frame, const GfxRenderer *renderer)
{
    if (!f || (frame != &f->frame[0] && frame != &f->frame[1]) || frame->owner != GFX_RENDERING)
        return GFX_INVALID;
    if (renderer && renderer->pending) return GFX_BUSY;
    frame->writable = false;
    frame->owner = GFX_READY;
    return GFX_OK;
}

GfxResult gfx_present(GfxFrames *f, const GfxTransport *t)
{
    if (!f || !t || !t->start || !t->poll) return GFX_INVALID;
    if (f->transmitting >= 0) return GFX_BUSY;
    for (int i = 0; i < 2; ++i) {
        GfxFrame *p = &f->frame[i];
        if (p->owner != GFX_READY) continue;
        if (!f->panel_valid) p->dirty.full = true;
        GfxResult result = t->start(t->context, &p->surface, &p->dirty);
        if (result == GFX_PENDING || result == GFX_OK) {
            f->latest = i;
            p->owner = result == GFX_PENDING ? GFX_TRANSMITTING : GFX_FREE;
            f->transmitting = result == GFX_PENDING ? i : -1;
            if (result == GFX_OK) f->panel_valid = true;
        } else if (result != GFX_BUSY) f->panel_valid = false;
        return result;
    }
    return GFX_INVALID;
}

GfxResult gfx_present_poll(GfxFrames *f, const GfxTransport *t)
{
    if (!f || !t || !t->poll) return GFX_INVALID;
    if (f->transmitting < 0) return GFX_OK;
    GfxResult result = t->poll(t->context);
    if (result == GFX_OK || result == GFX_TIMEOUT) {
        /* A backend may report terminal timeout only after it quiesces DMA. */
        f->frame[f->transmitting].owner = GFX_FREE;
        f->transmitting = -1;
        f->panel_valid = result == GFX_OK;
    } else if (result != GFX_PENDING) f->panel_valid = false;
    return result;
}

GfxResult gfx_present_wait(GfxFrames *f, const GfxTransport *t, uint32_t timeout)
{
    if (!f || !t || !t->cycles || !timeout || timeout > INT32_MAX) return GFX_INVALID;
    uint32_t start = t->cycles(t->context);
    for (uint32_t left = timeout; left; --left) {
        GfxResult result = gfx_present_poll(f, t);
        if (result != GFX_PENDING) return result;
        if (t->cycles(t->context) - start >= timeout) break;
    }
    return GFX_TIMEOUT; /* Caller timeout does not release ownership. */
}
