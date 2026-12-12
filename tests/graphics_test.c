#include "graphics.h"
#include <assert.h>
#include <limits.h>

static uint8_t storage[3][256];
static unsigned clock_counter;
static GfxResult transport_result, backend_result;
static GfxResult begin_spi(void *context, const GfxSurface *s, const GfxDirty *d)
{
    (void)context;
    assert(s && d);
    return GFX_PENDING;
}
static GfxResult poll_spi(void *context) { (void)context; return transport_result; }
static uint32_t clock_spi(void *context) { (void)context; return ++clock_counter; }
static GfxResult submit_op(void *context, const GfxOp *op)
{
    (void)context;
    assert(gfx_operation_valid(op));
    return backend_result;
}
static GfxResult poll_op(void *context) { (void)context; return GFX_TIMEOUT; }

int main(void)
{
    GfxSurface a,b,c;
    assert(!gfx_surface(&a, storage[0], 256, SIZE_MAX, 1, 2, GFX_RGB565, false));
    assert(!gfx_surface(&a, storage[0], 256, 4, 10, 4, GFX_RGB565, false));
    assert(!gfx_surface(&a, storage[0], 256, 24, 10, 4, (GfxFormat)-1, false));
    assert(!gfx_surface(&a, (void *)(UINTPTR_MAX-15), 256, 24, 10, 4, GFX_RGB565, false));
    assert(gfx_surface(&a, storage[0], 256, 24, 10, 10, GFX_RGB565_WIRE, false));
    assert(gfx_surface(&b, storage[1], 256, 24, 10, 10, GFX_RGB565_WIRE, false));
    assert(gfx_surface(&c, storage[2], 256, 40, 10, 6, GFX_ARGB8888, false));
    assert(gfx_rgb565(0xffff0000)==0xf800 && gfx_rgb565(0xff00ff00)==0x07e0 && gfx_rgb565(0xff0000ff)==0x001f);
    GfxRect r = {INT32_MIN, -5, INT32_MAX, 20};
    assert(!gfx_clip(&a,&r));
    r=(GfxRect){-2,-4,8,9};
    assert(gfx_clip(&a,&r) && r.x==0 && r.y==0 && r.w==6 && r.h==5);
    gfx_pixel(&a,2,1,0xffff0000);
    assert(storage[0][28]==0xf8 && storage[0][29]==0 && storage[0][20]==0);
    uint8_t swap[] = {0x00,0xf8,0xe0,0x07,0xff};
    gfx_swap565(swap,sizeof swap);
    assert(swap[0]==0xf8 && swap[1]==0 && swap[2]==0x07 && swap[3]==0xe0 && swap[4]==0xff);
    gfx_line(&a,INT32_MIN,INT32_MIN,INT32_MAX,INT32_MAX,0xffffffff);
    assert(gfx_color_at(&a,4,4)==0xffffffff);
    gfx_line(&a,INT32_MIN,INT32_MAX,INT32_MAX,INT32_MAX,0xffffffff);
    gfx_circle(&a,INT32_MIN,INT32_MAX,INT32_MAX,0xffffffff,false);
    gfx_text(&a,INT32_MIN,INT32_MIN,"X",0,0xffffffff);
    assert(!gfx_clip(&a,&(GfxRect){0,0,0,2}));

    GfxOp op;
    gfx_pixel(&a,0,0,0xff0000ff);
    gfx_pixel(&c,0,0,0x80ff0000);
    GfxRect one={0,0,1,1};
    assert(gfx_prepare(&op,GFX_BLEND,&a,one,&c,one,&a,one,0));
    assert(gfx_cpu(&op)==GFX_OK && storage[0][0]==0x80 && storage[0][1]==0x0f);
    for (unsigned x=0;x<6;++x)
        gfx_store(&a,x,0,0xff000000U | (x<<3));
    assert(gfx_prepare(&op,GFX_COPY,&a,(GfxRect){1,0,5,1},&a,(GfxRect){0,0,5,1},0,one,0));
    assert(gfx_cpu(&op)==GFX_OK);
    for (unsigned x=1;x<=5;++x) assert(storage[0][2*x+1]==x-1);
    assert(!gfx_prepare(&op,GFX_BLEND,&a,one,&c,one,0,one,0));

    GfxSurface rotated;
    assert(gfx_surface(&rotated, storage[1],256,24,6,10,GFX_RGB565_WIRE,true));
    gfx_pixel(&rotated,1,2,0xff00ff00);
    assert(storage[1][38]==0x07 && storage[1][39]==0xe0);
    assert(gfx_bitmap(&rotated,0,0,&c,false)==GFX_OK);
    assert(gfx_color_at(&rotated,9,0)==0xffff0000);

    GfxDirty dirty={0};
    gfx_dirty_add(&dirty,&a,(GfxRect){0,0,3,3});
    gfx_dirty_add(&dirty,&a,(GfxRect){4,4,3,3});
    gfx_dirty_add(&dirty,&a,(GfxRect){2,2,3,3});
    assert(dirty.count==1 && dirty.rect[0].w==7 && dirty.rect[0].h==7);
    dirty=(GfxDirty){0};
    for (unsigned i=0;i<9;++i) gfx_dirty_add(&dirty,&a,(GfxRect){i,0,1,1});
    assert(dirty.full);

    GfxFrames f;
    assert(gfx_frames_init(&f,&a,&b));
    assert(!gfx_frames_init(&f,&a,&a));
    assert(gfx_frames_init(&f,&a,&b));
    GfxTransport t={0,begin_spi,poll_spi,clock_spi};
    GfxFrame *first=gfx_begin(&f,false);
    assert(first && first->owner==GFX_RENDERING);
    gfx_pixel(&first->surface,0,0,0xffff0000);
    assert(gfx_end(&f,first,0)==GFX_OK);
    assert(gfx_present(&f,&t)==GFX_PENDING && first->owner==GFX_TRANSMITTING);
    gfx_pixel(&first->surface,0,0,0xff0000ff);
    assert(gfx_color_at(&first->surface,0,0)==0xffff0000);
    assert(!gfx_prepare(&op,GFX_FILL,&first->surface,one,0,one,0,one,0));
    GfxFrame *second=gfx_begin(&f,true);
    assert(second && second!=first && !gfx_begin(&f,false));
    assert(gfx_color_at(&second->surface,0,0)==0xffff0000);
    transport_result=GFX_PENDING;
    assert(gfx_present_wait(&f,&t,3)==GFX_TIMEOUT && first->owner==GFX_TRANSMITTING);
    transport_result=GFX_OK;
    assert(gfx_present_poll(&f,&t)==GFX_OK && first->owner==GFX_FREE);
    assert(gfx_end(&f,second,0)==GFX_OK && gfx_present(&f,&t)==GFX_PENDING);
    transport_result=GFX_FAULT;
    assert(gfx_present_poll(&f,&t)==GFX_FAULT && second->owner==GFX_TRANSMITTING);

    GfxRenderer renderer={.backend={0,submit_op,poll_op}};
    assert(gfx_prepare(&op,GFX_FILL,&a,one,0,one,0,one,0xff00ff00));
    backend_result=GFX_UNSUPPORTED;
    assert(gfx_submit(&renderer,&op)==GFX_OK && storage[0][0]==0x07);
    backend_result=GFX_PENDING;
    bool writable=true;
    op.dst.writable=&writable;
    assert(gfx_submit(&renderer,&op)==GFX_PENDING && gfx_submit(&renderer,&op)==GFX_BUSY);
    assert(!writable);
    assert(gfx_poll(&renderer)==GFX_TIMEOUT && !renderer.pending && writable);
    op.target.x=INT32_MAX;
    assert(gfx_submit(&renderer,&op)==GFX_INVALID);
    return 0;
}
