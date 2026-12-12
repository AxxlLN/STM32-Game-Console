#include "graphics_dma2d/record.h"
#include "graphics_dma2d/transport.h"
#include "display_highspeed/highspeed.h"
#include "performance_clock/performance.h"
#include "platform.h"

__attribute__((section(".graphics_diag"))) volatile GraphicsRecord bringup_graphics_dma2d;
__attribute__((section(".highspeed_diag"))) volatile HighspeedRecord bringup_display_highspeed;
__attribute__((section(".performance_dma_diag"))) _Alignas(2048) volatile DisplayDmaDiagnostics bringup_display_dma;

enum { WIDTH = 320, HEIGHT = 240, TILE_W = 64, TILE_H = 32, TILE_SIZE = TILE_W * TILE_H };
static struct { _Alignas(32) uint8_t lower[32], data[DMA_FRAME_BYTES], upper[32]; } framebuffer[2];
static struct { _Alignas(32) uint8_t lower[32], data[8192], upper[32]; } tiles[4];
static GfxSurface out, expected, foreground, background;
static GfxFrames frames;
static GraphicsSpi spi;
static GfxTransport transport;
static GfxDma2d dma;
static GfxRenderer renderer;
static volatile GraphicsRecord *const record = &bringup_graphics_dma2d;

/* Reuse the Stage 13 transport and clock adapter. Stage 14 uses its own timing record. */
void highspeed_trace_setup(uint32_t a, uint32_t b) { (void)a; (void)b; }
void highspeed_trace_complete(uint32_t a) { (void)a; }
void highspeed_trace_start(uint32_t a) { (void)a; }
void highspeed_trace_close(void) {}
void highspeed_record_stop(unsigned error, unsigned exception)
{
    (void)exception;
    record->error = error;
    record->spi_blocks = bringup_display_dma.blocks;
    record->spi_faults = bringup_display_dma.faults;
    record->status = 3;
}

void *memcpy(void *dst, const void *src, size_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

void *memset(void *dst, int value, size_t n)
{
    uint8_t *d = dst;
    for (size_t i = 0; i < n; ++i) d[i] = (uint8_t)value;
    return dst;
}

static uint32_t cycles(void) { return DWT->CYCCNT; }

static void counters(void)
{
    record->dma_jobs = dma.completed; record->dma_errors = dma.errors;
    record->dma_irqs = dma.irq_count; record->dma_timeouts = dma.timeouts;
    record->dma_recoveries = dma.recoveries;
    record->fault = dma.fault;
    record->spi_blocks = bringup_display_dma.blocks; record->spi_faults = bringup_display_dma.faults;
}

static _Noreturn void fail(unsigned error)
{
    counters();
    if (record->mode < G14_METRICS) ++record->stats[record->mode].errors;
    if (spi.job.state != JOB_IDLE && spi.job.state != JOB_FAILED) (void)dma_hw_abort(error);
    performance_stop(error);
}

static void sample(unsigned id, uint32_t elapsed, unsigned pixels, unsigned bytes)
{
    volatile GraphicsMetric *m = &record->stats[id];
    if (m->count >= GFX14_SAMPLES) fail(GFX_INVALID);
    m->pixels += pixels;
    m->bytes += bytes;
    m->samples[m->count] = elapsed;
    ++m->count;
}

static void spi_poll(void)
{
    if (frames.transmitting < 0) return;
    GfxResult state = gfx_present_poll(&frames, &transport);
    if (state != GFX_OK && state != GFX_PENDING) fail(spi.job.error ? spi.job.error : state);
}

static void spi_wait(void)
{
    if (gfx_present_wait(&frames, &transport, spi.job.core_hz / 3U) != GFX_OK)
        fail(spi.job.error ? spi.job.error : GFX_TIMEOUT);
}

static GfxFrame *begin(bool preserve)
{
    GfxFrame *frame = gfx_begin(&frames, preserve);
    if (!frame) fail(GFX_BUSY);
    return frame;
}

static void present(GfxFrame *frame, bool partial)
{
    if (gfx_end(&frames, frame, &renderer) != GFX_OK) fail(GFX_BUSY);
    GfxResult result = gfx_present(&frames, &transport);
    if (result != GFX_PENDING && result != GFX_OK) fail(spi.job.error ? spi.job.error : result);
    if (partial) ++record->partials;
    else ++record->frames;
}

static GfxResult finish_dma(GfxResult result)
{
    uint32_t start = cycles();
    while (result == GFX_PENDING && cycles() - start < spi.job.core_hz / 3U) {
        spi_poll();
        result = gfx_poll(&renderer);
    }
    if (result == GFX_PENDING || result == GFX_BUSY) fail(GFX_TIMEOUT);
    return result;
}

static void guarded_compare(const GfxSurface *a, const GfxSurface *b)
{
    unsigned bytes = a->width * gfx_pixel_bytes(a->format);
    for (unsigned y = 0; y < a->height; ++y)
        for (unsigned x = 0; x < bytes; ++x) {
            uint8_t value = a->pixels[y * a->stride + x], reference = b->pixels[y * b->stride + x];
            if (value == reference) continue;
            if (!record->comparison_errors) {
                record->first_mismatch = y * a->stride + x;
                record->expected = reference;
                record->actual = value;
            }
            ++record->comparison_errors;
            return;
        }
}

static bool guards(void)
{
    for (unsigned n = 0; n < 4; ++n)
        for (unsigned i = 0; i < 32; ++i)
            if (tiles[n].lower[i] != 0x5a || tiles[n].upper[i] != 0xa5) return false;
    for (unsigned n = 0; n < 2; ++n)
        for (unsigned i = 0; i < 32; ++i)
            if (framebuffer[n].lower[i] != 0x5a || framebuffer[n].upper[i] != 0xa5) return false;
    return true;
}

static void initialize_assets(void)
{
    for (unsigned i = 0; i < 4; ++i) {
        memset(tiles[i].lower, 0x5a, 32);
        memset(tiles[i].upper, 0xa5, 32);
    }
    for (unsigned n = 0; n < 2; ++n) {
        memset(framebuffer[n].lower, 0x5a, 32);
        memset(framebuffer[n].upper, 0xa5, 32);
    }
    if (!gfx_surface(&out, tiles[0].data, sizeof tiles[0].data, 128, TILE_W, TILE_H, GFX_RGB565_WIRE, false) ||
        !gfx_surface(&expected, tiles[1].data, sizeof tiles[1].data, 128, TILE_W, TILE_H, GFX_RGB565_WIRE, false) ||
        !gfx_surface(&foreground, tiles[2].data, sizeof tiles[2].data, 256, TILE_W, TILE_H, GFX_ARGB8888, false) ||
        !gfx_surface(&background, tiles[3].data, sizeof tiles[3].data, 128, TILE_W, TILE_H, GFX_RGB565, false))
        fail(GFX_INVALID);
    for (unsigned y = 0; y < TILE_H; ++y)
        for (unsigned x = 0; x < TILE_W; ++x) {
            gfx_store(&foreground, x, y, (uint32_t)(x * 4U) << 24 | (y * 7U << 16) | 0x80ffU);
            gfx_store(&background, x, y, 0xff20b000U | y * 7U);
        }
    record->asset_ok = guards();
}

static void probe_swap(void)
{
    static const uint32_t palette[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffffff,
                                      0xff000000, 0xff22a576, 0xffa73492};
    const GfxRect pair = {0,0,2,1};
    if (!dma.available) return;
    for (unsigned i = 0; i < sizeof palette / sizeof *palette; ++i) {
        GfxOp op;
        uint16_t value = gfx_rgb565(palette[i]);
        if (!gfx_prepare(&op, GFX_FILL, &out, pair, 0, pair, 0, pair, palette[i])) fail(GFX_INVALID);
        GfxResult result = gfx_submit(&renderer, &op);
        if (result != GFX_PENDING || finish_dma(result) != GFX_OK ||
            out.pixels[0] != value >> 8 || out.pixels[1] != (uint8_t)value ||
            out.pixels[2] != value >> 8 || out.pixels[3] != (uint8_t)value) {
            dma.swap = false;
            return;
        }
    }
    record->swap_ok = 1;
}

static void draw_full(GfxFrame *f, uint32_t n)
{
    for (unsigned y = 0; y < DMA_LCD_H; ++y) {
        high_render_row(gfx_native_pixel(&f->surface, 0, y), y, HIGH_ANIMATION, n);
        if ((y & 7U) == 7U) spi_poll();
    }
}

static void microbench(void)
{
    const GfxRect all = {0,0,TILE_W,TILE_H};
    for (unsigned concurrent = 0; concurrent < 2; ++concurrent)
        for (unsigned mode = 0; mode < 4; ++mode)
            for (unsigned hw = 0; hw < 2; ++hw) {
                unsigned id = concurrent * 8U + mode * 2U + hw;
                record->mode = id;
                GfxSurface actual = out, ref = expected, src = foreground;
                if (mode == GFX_COPY) {
                    src = background;
                    src.format = GFX_RGB565;
                    actual.format = ref.format = GFX_RGB565;
                } else if (!dma.swap) actual.format = ref.format = GFX_RGB565;
                for (unsigned n = 0; n < 12; ++n) {
                    record->sample = n;
                    GfxOp op, reference;
                    if (!gfx_prepare(&op, mode, &actual, all, &src, all, &background, all, 0xff2384a9U) ||
                        !gfx_prepare(&reference, mode, &ref, all, &src, all, &background, all, 0xff2384a9U))
                        fail(GFX_INVALID);
                    if (concurrent) {
                        GfxFrame *f = begin(false);
                        draw_full(f, n);
                        present(f, false);
                        spi_poll();
                    }
                    uint32_t c0 = dma.cache_cycles, s0 = dma.setup_cycles, q0 = dma.irq_cycles;
                    uint32_t start = cycles();
                    GfxResult result = hw ? renderer.backend.start(renderer.backend.context, &op) : gfx_cpu(&op);
                    if (result == GFX_PENDING) {
                        renderer.pending = true;
                        result = finish_dma(result);
                    }
                    uint32_t elapsed = cycles() - start;
                    if (concurrent) spi_wait();
                    unsigned bytes = TILE_SIZE * 2U;
                    if (mode != GFX_FILL) bytes += TILE_SIZE * gfx_pixel_bytes(src.format);
                    if (mode == GFX_BLEND) bytes += TILE_SIZE * 2U;
                    if (result != GFX_OK) { ++record->stats[id].errors; continue; }
                    sample(id, elapsed, TILE_SIZE, bytes);
                    if (hw) {
                        if (mode == GFX_FILL) {
                            sample(concurrent ? G14_CACHE_ACTIVE : G14_CACHE,
                                   dma.cache_cycles - c0, TILE_SIZE, 2U * TILE_SIZE);
                            sample(concurrent ? G14_SETUP_ACTIVE : G14_SETUP,
                                   dma.setup_cycles - s0, TILE_SIZE, 2U * TILE_SIZE);
                            sample(concurrent ? G14_IRQ_ACTIVE : G14_IRQ,
                                   dma.irq_cycles - q0, TILE_SIZE, 2U * TILE_SIZE);
                        }
                        if (gfx_cpu(&reference) != GFX_OK) fail(GFX_INVALID);
                        guarded_compare(&actual, &ref);
                    }
                }
            }
    record->mode = G14_METRICS;
    for (unsigned concurrent = 0; concurrent < 2; ++concurrent)
        for (unsigned n = 0; n < 16; ++n) {
            if (concurrent) {
                GfxFrame *f = begin(false);
                draw_full(f, n);
                present(f, false);
                spi_poll();
            }
            uint32_t start = cycles();
            gfx_swap565(out.pixels, TILE_SIZE * 2U);
            sample(concurrent ? G14_SWAP_ACTIVE : G14_SWAP, cycles() - start, TILE_SIZE, TILE_SIZE * 4U);
            if (concurrent) spi_wait();
        }
}

static void overlay(GfxFrame *f, unsigned n)
{
    GfxRect r = {20 + (int32_t)(n % 12U) * 18, 40, TILE_H, TILE_W};
    GfxOp op;
    if (!gfx_prepare(&op, GFX_FILL, &f->surface, r, 0, r, 0, r, 0xffe05020U)) fail(GFX_INVALID);
    GfxResult result = gfx_submit(&renderer, &op);
    if (result == GFX_OK) ++record->fallback;
    if (result == GFX_PENDING && frames.transmitting >= 0) ++record->concurrent;
    if (finish_dma(result) != GFX_OK) fail(GFX_FAULT);
}

static void validate_formats(void)
{
    static const GfxFormat formats[] = {GFX_RGB565, GFX_RGB888, GFX_ARGB8888, GFX_ARGB1555, GFX_ARGB4444};
    const GfxRect all = {0,0,14,4};
    for (unsigned n = 0; n < sizeof formats / sizeof *formats; ++n) {
        for (unsigned reverse = 0; reverse < 2; ++reverse) {
            GfxSurface src, dst, ref;
            GfxFormat input = reverse ? formats[n] : GFX_ARGB8888;
            GfxFormat output = reverse ? GFX_ARGB8888 : formats[n];
            if (!gfx_surface(&src, tiles[2].data, 8192, 16 * gfx_pixel_bytes(input), 16, 4, input, false) ||
                !gfx_surface(&dst, tiles[0].data, 8192, 16 * gfx_pixel_bytes(output), 16, 4, output, false) ||
                !gfx_surface(&ref, tiles[1].data, 8192, 16 * gfx_pixel_bytes(output), 16, 4, output, false))
                fail(GFX_INVALID);
            memset(dst.pixels, 0x6d, dst.stride * dst.height);
            memset(ref.pixels, 0x6d, ref.stride * ref.height);
            for (unsigned x = 0; x < 14; ++x)
                for (unsigned y = 0; y < 4; ++y)
                    gfx_store(&src, x, y, 0xc05720a0U + x * 0x00050901U + y * 0x06000000U);
            GfxOp op, cpu;
            if (!gfx_prepare(&op, GFX_CONVERT,&dst,all,&src,all,0,all,0) ||
                !gfx_prepare(&cpu,GFX_CONVERT,&ref,all,&src,all,0,all,0) || gfx_cpu(&cpu) != GFX_OK)
                fail(GFX_INVALID);
            GfxResult result = renderer.backend.start(renderer.backend.context, &op);
            if (result != GFX_PENDING) continue;
            renderer.pending = true;
            if (finish_dma(result) != GFX_OK) continue;
            uint32_t errors = record->comparison_errors;
            guarded_compare(&dst,&ref);
            if (record->comparison_errors == errors) ++record->format_checks;
        }
    }
    /* Format probes deliberately reuse the same private workspace. */
    initialize_assets();
}

static void frame_integrity(void)
{
    for (unsigned n = 0; n < 2; ++n) {
        GfxFrame *f = begin(false);
        draw_full(f, n);
        uint32_t before = high_hash(f->surface.pixels, DMA_FRAME_BYTES);
        present(f, false);
        spi_wait();
        SCB_InvalidateDCache_by_Addr(f->surface.pixels, DMA_FRAME_BYTES);
        if (high_hash(f->surface.pixels, DMA_FRAME_BYTES) != before) fail(DMA_INTEGRITY);
        record->frame_integrity |= 1U << (f == &frames.frame[1]);
    }
}

static void scene(unsigned n)
{
    static const char *const names[] = {"RED","GREEN","BLUE","WHITE","BLACK","COLOR GRADIENT",
        "RECTANGLES","LINES","CIRCLES","CLIPPING","BITMAP","ALPHA BLENDING","ASCII TEXT"};
    GfxFrame *f = begin(false);
    GfxSurface *s = &f->surface;
    if (n < 5) {
        static const uint32_t colors[] = {0xffff0000,0xff00ff00,0xff0000ff,0xffffffff,0xff000000};
        GfxRect all = {0,0,WIDTH,HEIGHT};
        GfxOp op;
        if (!gfx_prepare(&op,GFX_FILL,s,all,0,all,0,all,colors[n])) fail(GFX_INVALID);
        GfxResult result = gfx_submit(&renderer,&op);
        if (result == GFX_OK) ++record->fallback;
        if (finish_dma(result) != GFX_OK) fail(GFX_FAULT);
    } else if (n == 5) {
        for (unsigned y = 0; y < DMA_LCD_H; ++y)
            high_render_row(gfx_native_pixel(s, 0, y), y, HIGH_GRADIENT, 0);
    } else {
        gfx_clear(s, 0xff182438);
        switch (n) {
        case 6: gfx_rect(s,(GfxRect){40,55,180,110},0xff54e580,false); overlay(f, 3); break;
        case 7: for (int i=0;i<320;i+=20) gfx_line(s,0,45,i,239,0xff54e580); break;
        case 8: gfx_circle(s,100,130,61,0xffffb040,false); gfx_circle(s,218,130,56,0xff48b0ff,true); break;
        case 9: gfx_rect(s,(GfxRect){-48,60,120,80},0xff54e580,true);
                gfx_circle(s,298,208,57,0xffffb040,true); break;
        case 10: (void)gfx_bitmap(s,48,66,&background,false); (void)gfx_bitmap(s,156,120,&foreground,false); break;
        case 11: (void)gfx_bitmap(s,48,80,&background,false); (void)gfx_bitmap(s,72,92,&foreground,true); break;
        case 12: gfx_text(s,16,70,"Game SDK\nRGB565 / DMA2D\n0123456789 !?",2,0xff65dcff); break;
        }
    }
    if (n >= 5) gfx_text(s,8,8,names[n],2,0xffffffff);
    present(f,false);
    spi_wait();
    bringup_delay(500);
}

static void full_pipeline(bool mixed)
{
    unsigned metric = mixed ? G14_MIXED : G14_FULL;
    record->mode = metric;
    GfxFrame *f = begin(false);
    draw_full(f, 0);
    uint32_t mark = cycles();
    for (unsigned n = 0; n < GFX14_SAMPLES; ++n) {
        present(f, false);
        spi_poll();
        if (n + 1 < GFX14_SAMPLES) {
            f = begin(false);
            draw_full(f, n + 1);
            if (mixed) {
                overlay(f, n);
                gfx_text(&f->surface, 8, 8, "CPU + DMA2D + SPI", 1, 0xffffffff);
            }
        }
        spi_wait();
        uint32_t now = cycles();
        sample(metric, now - mark, WIDTH * HEIGHT, DMA_FRAME_BYTES);
        mark = now;
    }
    record->mode = G14_METRICS;
}

static void dirty_pipeline(void)
{
    GfxFrame *f = begin(false);
    gfx_clear(&f->surface, 0xff182438);
    gfx_text(&f->surface, 8, 12, "DIRTY RECT / MOVING SPRITE", 1, 0xffffffff);
    present(f,false);
    spi_wait();
    GfxRect previous = {16,84,TILE_W,TILE_H};
    record->mode = G14_PARTIAL;
    for (unsigned n = 0; n < GFX14_SAMPLES; ++n) {
        uint32_t start = cycles();
        f = begin(true);
        GfxRect rect = {16 + (int32_t)n * 9, 84, TILE_W, TILE_H};
        gfx_rect(&f->surface,previous,0xff182438,true);
        (void)gfx_bitmap(&f->surface,rect.x,rect.y,&foreground,true);
        gfx_dirty_add(&f->dirty,&f->surface,previous);
        gfx_dirty_add(&f->dirty,&f->surface,rect);
        uint32_t before = bringup_display_dma.tx_bytes;
        present(f,true);
        spi_wait();
        sample(G14_PARTIAL, cycles()-start, (bringup_display_dma.tx_bytes-before)/2U,
               bringup_display_dma.tx_bytes-before);
        previous=rect;
        bringup_delay(40);
    }
    record->mode = G14_METRICS;
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    record->magic = GFX14_MAGIC; record->version = 1; record->size = sizeof *record;
    record->status = 1; record->stage = 1; record->idcode = bringup_device_id;
    record->mode = G14_METRICS;
    performance_begin();
    bringup_display_dma.magic = 0x4c444d31U;
    bringup_display_dma.version = 4;
    bringup_display_dma.v4.profile = DISPLAY_DMA_PROFILE;
    bringup_display_dma.cpu_hz = HSI_HZ;
    bringup_display_dma.early.dbgmcu_idcode = bringup_device_id;
    if (!board_lcd_prepare_counter() || board_lcd_gpio_init()) fail(DMA_SETUP);
    record->cpu = spi.job.core_hz = board_dma_clock_init();
    if (!spi.job.core_hz) fail(DMA_CLOCK);
    bringup_display_dma.cpu_hz = spi.job.core_hz;
    performance_validate_memory_cpu();
    performance_enable_caches();
    unsigned error = dma_lcd_init();
    if (!error) error = board_dma_irq_start();
    if (!error) error = board_lcd_set_rate(HIGH_SCK_HZ);
    if (error) fail(error);
    record->sck = spi.job.sck = bringup_display_dma.sck_hz;
    GfxSurface a, b;
    if (!gfx_surface(&a, framebuffer[0].data, DMA_FRAME_BYTES, 480, WIDTH, HEIGHT, GFX_RGB565_WIRE, true) ||
        !gfx_surface(&b, framebuffer[1].data, DMA_FRAME_BYTES, 480, WIDTH, HEIGHT, GFX_RGB565_WIRE, true) ||
        !gfx_frames_init(&frames, &a, &b)) fail(GFX_INVALID);
    for (unsigned i = 0; i < 2; ++i)
        record->frame_base[i] = bringup_display_dma.v4.frame_base[i] = (uintptr_t)framebuffer[i].data;
    transport = graphics_spi(&spi);
    (void)gfx_dma2d_init(&dma, spi.job.core_hz, true);
    renderer.backend = gfx_dma2d_backend(&dma);
    record->stage = 2;
    initialize_assets();
    probe_swap();
    const GfxRect single = {0,0,1,1};
    GfxOp odd;
    if (!gfx_prepare(&odd,GFX_FILL,&out,single,0,single,0,single,0xff00ff00U) ||
        gfx_submit(&renderer,&odd) != GFX_OK || out.pixels[0] != 0x07 || out.pixels[1] != 0xe0)
        fail(DMA_INTEGRITY);
    ++record->fallback;
    validate_formats();
    frame_integrity();
    record->stage = 3;
    microbench();
    record->stage = 4;
    for (unsigned n = 0; n < 13; ++n) scene(n);
    record->stage = 5;
    dirty_pipeline();
    record->stage = 6;
    full_pipeline(false);
    full_pipeline(true);

    uint64_t total = 0;
    for (unsigned i = 0; i < record->stats[G14_FULL].count; ++i)
        total += record->stats[G14_FULL].samples[i];
    record->target_met = high_fps_target(total, record->stats[G14_FULL].count, spi.job.core_hz);
    record->guards = guards();
    counters();
    board_lcd_snapshot();
    record->stage = 7;
    bool measured = dma.available && record->swap_ok && !record->comparison_errors && record->guards &&
                    !dma.errors && !bringup_display_dma.faults && record->concurrent &&
                    record->format_checks == 10 && record->frame_integrity == 3 && record->asset_ok && record->fallback;
    for (unsigned i = 0; i < 16; ++i) measured = measured && record->stats[i].count == 12;
    record->status = !measured ? 3 : record->target_met ? 2 : 4;
    for (;;) bringup_stage(record->status == 2 ? 7 : record->status == 4 ? 6 : 3);
}
