#include "transport.h"
#include <assert.h>

_Alignas(32) static uint8_t pixels[DMA_FRAME_BYTES];
static bool selected, active;
static uint32_t timebase;
static unsigned offset, calls, closed, window_x, window_y, window_w, window_h;

unsigned dma_hw_window(unsigned x, unsigned y, unsigned w, unsigned h)
{
    assert(!selected && x + w <= DMA_LCD_W && y + h <= DMA_LCD_H);
    selected = true;
    window_x=x; window_y=y; window_w=w; window_h=h;
    offset=0;
    return 0;
}
unsigned dma_hw_launch(const uint8_t *data, uint16_t count)
{
    assert(selected && !active && dma_cache_span((uintptr_t)data, count));
    unsigned rowbytes = window_w * 2U;
    assert(offset + count <= window_h * rowbytes);
    for (unsigned i=0;i<count;++i) {
        unsigned p=offset+i;
        assert(data[i]==pixels[(window_y+p/rowbytes)*480U+window_x*2U+p%rowbytes]);
    }
    offset+=count;
    ++calls;
    active=true;
    return 0;
}
unsigned dma_hw_status(unsigned *signals)
{
    assert(active && selected);
    *signals=SIGNAL_TC|SIGNAL_EOT;
    return 0;
}
void dma_hw_finish_block(void) { assert(active && selected); active=false; }
void dma_hw_close(void)
{
    assert(selected && !active && offset==window_w*window_h*2U);
    selected=false;
    ++closed;
}
bool dma_hw_abort(unsigned error) { (void)error; assert(false); return false; }
uint32_t dma_hw_cycles(void) { return ++timebase * 100U; }

int main(void)
{
    GfxSurface s;
    assert(gfx_surface(&s,pixels,sizeof pixels,480,320,240,GFX_RGB565_WIRE,true));
    for (unsigned i=0;i<sizeof pixels;++i) pixels[i]=(i/2U ^ i/9U);
    GraphicsSpi spi={.job={.core_hz=64000000,.sck=12500000}};
    GfxTransport t=graphics_spi(&spi);
    GfxDirty dirty={.full=true};
    assert(t.start(t.context,&s,&dirty)==GFX_PENDING);
    GfxResult result=GFX_PENDING;
    for (unsigned i=0;i<40 && result==GFX_PENDING;++i) result=t.poll(t.context);
    assert(result==GFX_OK && calls==3 && closed==1);
    dirty=(GfxDirty){0};
    gfx_dirty_add(&dirty,&s,(GfxRect){10,81,19,25});
    assert(t.start(t.context,&s,&dirty)==GFX_PENDING);
    result=GFX_PENDING;
    for (unsigned i=0;i<40 && result==GFX_PENDING;++i) result=t.poll(t.context);
    assert(result==GFX_OK && closed==2 && calls==6);
    assert(window_x==128 && window_y==10 && window_w==32 && window_h==19);
    return 0;
}
