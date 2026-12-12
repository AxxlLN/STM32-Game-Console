#include "display_highspeed/highspeed.h"
#include "performance_clock/performance.h"
#include "platform.h"

#ifndef HIGH_STATIC_ENABLED
#define HIGH_STATIC_ENABLED 0
#endif

__attribute__((section(".highspeed_diag")))
volatile HighspeedRecord bringup_display_highspeed;
__attribute__((section(".performance_dma_diag")))
_Alignas(2048) volatile DisplayDmaDiagnostics bringup_display_dma;

_Alignas(DMA_LINE) static uint8_t pixels[2][DMA_FRAME_BYTES];
_Static_assert(DMA_LCD_W == HIGH_H && DMA_LCD_H == HIGH_W && DMA_FRAME_BYTES % DMA_LINE == 0,
               "landscape, native layout and cache spans");
static DmaSlot slots[] = {{.data = pixels[0]}, {.data = pixels[1]}};
static DmaJob job;
static volatile HighspeedRecord *const d = &bringup_display_highspeed;
static volatile HighMetricData *metric;
static uint32_t next_gap_start, baseline_irq, baseline_blocks;
static bool gap_pending;
static struct { uint64_t clean, setup, gaps, foreground, render; } timing;
static void metric_totals(void);

#ifdef HIGH_STRESS_TELEMETRY
enum { STRESS_SECONDS = 1800 };
static struct {
    uint32_t mark, bytes, blocks, tc_irqs, faults, error_irqs, spi_errors, recoveries, failed;
    uint32_t integrity[2];
} stress_base;

static void stress_begin(void)
{
    stress_base.bytes = bringup_display_dma.tx_bytes;
    stress_base.blocks = bringup_display_dma.blocks;
    stress_base.tc_irqs = bringup_display_dma.tc_irqs;
    stress_base.faults = bringup_display_dma.faults;
    stress_base.error_irqs = bringup_display_dma.error_irqs;
    stress_base.spi_errors = d->spi_errors;
    stress_base.recoveries = d->recovery_attempts;
    stress_base.failed = d->failed;
    for (unsigned i = 0; i < 2; ++i) stress_base.integrity[i] = d->integrity_checks[i];
    d->stress.target_seconds = STRESS_SECONDS;
    d->stress.version = 1;
    stress_base.mark = dma_hw_cycles();
}

static void stress_progress(void)
{
    volatile HighStressData *s = &d->stress;
    const uint32_t now = dma_hw_cycles();
    const uint32_t elapsed = high_cycle_delta(stress_base.mark, now);
    d->stress_cycles += elapsed;
    if (now < stress_base.mark) ++s->wraps;
    if (elapsed > s->interval_max) s->interval_max = elapsed;
    stress_base.mark = now;

    const uint32_t bytes = bringup_display_dma.tx_bytes;
    s->bytes += (uint32_t)(bytes - stress_base.bytes);
    stress_base.bytes = bytes;
    s->blocks = bringup_display_dma.blocks - stress_base.blocks;
    s->tc_irqs = bringup_display_dma.tc_irqs - stress_base.tc_irqs;
    s->dma_faults = bringup_display_dma.faults - stress_base.faults;
    s->dma_error_irqs = bringup_display_dma.error_irqs - stress_base.error_irqs;
    s->spi_errors = d->spi_errors - stress_base.spi_errors;
    s->recoveries = d->recovery_attempts - stress_base.recoveries;
    s->failed_frames = d->failed - stress_base.failed;
    for (unsigned i = 0; i < 2; ++i) s->integrity[i] = d->integrity_checks[i] - stress_base.integrity[i];
}

static void stress_sample(bool full, uint32_t start, uint32_t end)
{
    volatile HighStressData *s = &d->stress;
    volatile uint32_t *const min = full ? &s->full_min : &s->partial_min;
    volatile uint32_t *const max = full ? &s->full_max : &s->partial_max;
    volatile uint32_t *const count = full ? &s->full_samples : &s->partial_samples;
    volatile uint64_t *const total = full ? &s->full_cycles : &s->partial_cycles;
    uint32_t cycles = high_cycle_delta(start, end);
    if (!*count || cycles < *min) *min = cycles;
    if (cycles > *max) *max = cycles;
    *total += cycles;
    ++*count;
}

static bool stress_counters_valid(void)
{
    const volatile HighStressData *s = &d->stress;
    return !s->dma_faults && !s->dma_error_irqs && !s->spi_errors &&
           !s->recoveries && !s->failed_frames &&
           s->full_samples == d->stress_frames && s->partial_samples == d->stress_partials &&
           s->integrity[0] && s->integrity[1] && d->stress_partials &&
           s->blocks == s->tc_irqs && s->blocks == 3U * d->stress_frames + d->stress_partials &&
           s->bytes == (uint64_t)d->stress_frames * DMA_FRAME_BYTES + (uint64_t)d->stress_partials * 2560U;
}
#endif

void highspeed_trace_setup(uint32_t cycles, uint32_t clean)
{
    timing.clean += clean;
    timing.setup += cycles - clean;
}

void highspeed_trace_complete(uint32_t now)
{
    next_gap_start = now;
    gap_pending = true;
}

void highspeed_trace_start(uint32_t now)
{
    if (gap_pending) timing.gaps += now - next_gap_start;
    gap_pending = false;
}

void highspeed_trace_close(void)
{
    gap_pending = false;
}

void highspeed_record_stop(unsigned error, unsigned exception)
{
    d->last_stage = d->stage;
    d->last_error = d->error = error;
    d->exception = exception;
    if (d->in_frame) {
        if (d->in_frame == 1U) ++d->failed;
        d->in_frame = 0;
        if (metric) ++metric->failures;
    }
    if (metric) metric_totals();
    if (d->stress_status == HIGH_RUNNING) {
#ifdef HIGH_STRESS_TELEMETRY
        if (d->stress.version) stress_progress();
#endif
        d->stress_status = HIGH_FAILED;
    }
    __DMB();
    d->status = HIGH_FAILED;
}

static _Noreturn void fail(unsigned error)
{
    if (job.state == JOB_FAILED && dma_job_recover(&job)) {
        /* The driver already made the stream safe/reset SPI. Never retry a
           measured frame or promote the rate after an error. */
        ++d->recovery_attempts;
        ++bringup_display_dma.recoveries;
    } else if (job.state != JOB_FAILED && !bringup_display_dma.faults) {
        (void)dma_hw_abort(error);
    }
    performance_stop(error);
}

static void set_stage(enum HighStage stage)
{
    d->stage = stage;
    bringup_display_dma.stage = stage;
    performance_capture();
}

static void publish_slots(void)
{
    bringup_display_dma.state = job.state;
    bringup_display_dma.slot0 = slots[0].owner;
    bringup_display_dma.slot1 = slots[1].owner;
}

static void service(void)
{
    uint32_t start = dma_hw_cycles();
    dma_job_poll(&job);
    timing.foreground += dma_hw_cycles() - start;
    if (job.state == JOB_FAILED) fail(job.error);
}

static void wait_frame(void)
{
    while (job.state != JOB_IDLE) {
        service();
        if (job.state == JOB_SHIFT) {
            uint32_t quiet = dma_hw_cycles();
            while (dma_hw_cycles() - quiet < job.core_hz / 250000U) {}
        }
    }
    d->in_frame = 0;
    publish_slots();
}

static void render(DmaSlot *slot, enum HighPattern pattern, uint32_t frame, bool overlap)
{
    if (!dma_slot_render(slot, DMA_FRAME_BYTES)) fail(DMA_BAD_ARGUMENT);
    if (overlap && (!job.slot || job.slot == slot || job.slot->owner != SLOT_ACTIVE))
        fail(DMA_INTEGRITY);
    /* Yield every eight rows while another slot is active. Exclude DMA
       service itself from the render bucket. */
    unsigned step = overlap ? 8U : DMA_LCD_H;
    for (unsigned y = 0; y < DMA_LCD_H; y += step) {
        uint32_t start = dma_hw_cycles();
        for (unsigned n = y; n < y + step; ++n)
            high_render_row(slot->data + n * DMA_LCD_W * 2U, n, pattern, frame);
        timing.render += dma_hw_cycles() - start;
        if (overlap) service();
    }
    if (!dma_slot_publish(slot)) fail(DMA_BAD_ARGUMENT);
}

static void start_frame(DmaSlot *slot, unsigned x, unsigned y, unsigned w, unsigned h)
{
    d->in_frame = w == DMA_LCD_W && h == DMA_LCD_H ? 1U : 2U;
    uint32_t start = dma_hw_cycles();
    unsigned error = dma_job_begin(&job, x, y, w, h);
    if (!error) error = dma_job_submit(&job, slot);
    timing.foreground += dma_hw_cycles() - start;
    publish_slots();
    if (error) fail(error);
    service(); /* Allow DMA prefill/CSTART to progress before rendering the other slot. */
}

static void full_begin(DmaSlot *slot)
{
    start_frame(slot, 0, 0, DMA_LCD_W, DMA_LCD_H);
}

static void full_wait(void)
{
    wait_frame();
    ++d->completed;
    ++bringup_display_dma.frames;
    dma_early_enter(EARLY_FIRST_FRAME);
}

static void use_ready_pixels(DmaSlot *slot)
{
    if (!dma_slot_render(slot, DMA_FRAME_BYTES) || !dma_slot_publish(slot))
        fail(DMA_BAD_ARGUMENT);
}

static void integrity_before(unsigned slot)
{
    if (slots[slot].owner != SLOT_READY) fail(DMA_INTEGRITY);
    d->hash_before[slot] = high_hash(slots[slot].data, DMA_FRAME_BYTES);
}

static void integrity_after(unsigned slot)
{
    if (slots[slot].owner != SLOT_FREE) fail(DMA_INTEGRITY);
    SCB_InvalidateDCache_by_Addr(slots[slot].data, DMA_FRAME_BYTES);
    uint32_t actual = high_hash(slots[slot].data, DMA_FRAME_BYTES);
    d->hash_after[slot] = actual;
    if (actual != d->hash_before[slot]) {
        ++d->failed;
        dma_failed_check(0, UINT32_MAX, d->hash_before[slot], actual);
        fail(DMA_INTEGRITY);
    }
    ++d->integrity_checks[slot];
}

static void visual(void)
{
    set_stage(HIGH_VISUAL);
    for (unsigned pattern = HIGH_RED; pattern <= HIGH_RECT; ++pattern) {
        d->pattern = pattern;
        unsigned count = pattern == HIGH_RECT ? 15U : 1U;
        for (unsigned n = 0; n < count; ++n) {
            DmaSlot *slot = &slots[n & 1U];
            render(slot, (enum HighPattern)pattern, n, false);
            full_begin(slot);
            full_wait();
            bringup_delay(count == 1U ? 1000U : 90U);
        }
    }
}

static _Noreturn void static_visual(void)
{
    static const uint32_t extra_frames[] = {100, 101, 127};
    set_stage(HIGH_VISUAL);
    d->static_total = HIGH_ANIMATION + 1U + sizeof extra_frames / sizeof *extra_frames;
    d->static_hold_ms = 6000;
    for (unsigned n = 0; n < d->static_total; ++n) {
        unsigned slot = n & 1U;
        enum HighPattern pattern = n <= HIGH_ANIMATION ? (enum HighPattern)n : HIGH_ANIMATION;
        uint32_t sequence = n <= HIGH_ANIMATION ? 0 : extra_frames[n - HIGH_ANIMATION - 1U];
        d->static_case = n + 1U;
        d->static_frame = sequence;
        d->pattern = pattern;
        render(&slots[slot], pattern, sequence, false);
        integrity_before(slot);
        full_begin(&slots[slot]);
        full_wait();
        integrity_after(slot);
        bringup_led_set(true);
        bringup_delay(100);
        bringup_led_set(false);
        bringup_delay(d->static_hold_ms - 100U);
    }
    if (bringup_display_dma.blocks != d->static_total * 3U ||
        bringup_display_dma.tc_irqs != bringup_display_dma.blocks ||
        bringup_display_dma.tx_bytes != d->static_total * DMA_FRAME_BYTES ||
        bringup_display_dma.faults || bringup_display_dma.error_irqs || d->spi_errors ||
        d->integrity_checks[0] + d->integrity_checks[1] != d->static_total)
        fail(PERF_DMA_RESULT);
    set_stage(HIGH_DONE);
    board_lcd_snapshot();
    d->status = HIGH_PASS;
    for (;;) bringup_stage(7); /* Keep animation frame 127 on the LCD indefinitely. */
}

static void integrity(void)
{
    set_stage(HIGH_INTEGRITY);
    for (unsigned i = 0; i < 2; ++i) {
        render(&slots[i], HIGH_RANDOM, i, false);
        integrity_before(i);
        full_begin(&slots[i]);
        full_wait();
        integrity_after(i);
    }
    if (d->hash_after[0] == d->hash_after[1]) fail(DMA_INTEGRITY);
}

static void metric_begin(enum HighMetric mode, unsigned payload)
{
    metric = &d->metrics[mode];
    metric->payload = payload;
    baseline_irq = bringup_display_dma.irq_cycles;
    baseline_blocks = bringup_display_dma.blocks;
    timing.clean = timing.setup = timing.gaps = timing.render = timing.foreground = 0;
}

static void metric_sample(uint32_t cycles)
{
    unsigned n = metric->count;
    if (n >= HIGH_SAMPLES) fail(DMA_BAD_ARGUMENT);
    metric->samples[n] = cycles;
    metric->elapsed += cycles;
    metric->count = n + 1U;
}

static void metric_totals(void)
{
    metric->render = timing.render;
    metric->clean = timing.clean;
    metric->setup = timing.setup;
    metric->gaps = timing.gaps;
    metric->foreground = timing.foreground;
    metric->irq = (uint32_t)(bringup_display_dma.irq_cycles - baseline_irq);
    metric->blocks = bringup_display_dma.blocks - baseline_blocks;
}

static void metric_end(void)
{
    metric_totals();
    metric = 0;
}

static void raw(void)
{
    set_stage(HIGH_RENDER);
    metric_begin(METRIC_RENDER, DMA_FRAME_BYTES);
    for (unsigned n = 0; n < 32U; ++n) {
        DmaSlot *slot = &slots[n & 1U];
        uint64_t before = timing.render;
        render(slot, HIGH_ANIMATION, n, false);
        metric_sample(timing.render - before);
        slot->owner = SLOT_FREE; /* Never submitted. */
    }
    metric_end();
}

static void transport(void)
{
    set_stage(HIGH_TRANSPORT);
    render(&slots[0], HIGH_BARS, 0, false);
    render(&slots[1], HIGH_CHECKER8, 0, false);
    metric_begin(METRIC_TRANSPORT, DMA_FRAME_BYTES);
    for (unsigned n = 0; n < HIGH_SAMPLES; ++n) {
        DmaSlot *slot = &slots[n & 1U];
        uint32_t frame_start = dma_hw_cycles();
        if (n >= 2U) use_ready_pixels(slot);
        full_begin(slot);
        full_wait();
        metric_sample(dma_hw_cycles() - frame_start);
    }
    metric_end();
}

static void pipeline(void)
{
    set_stage(HIGH_PIPELINE);
    d->pattern = HIGH_ANIMATION;
    render(&slots[0], HIGH_ANIMATION, 0, false);
    metric_begin(METRIC_PIPELINE, DMA_FRAME_BYTES);
    uint32_t frame_start = dma_hw_cycles();
    for (unsigned n = 0; n < HIGH_SAMPLES; ++n) {
        full_begin(&slots[n & 1U]);
        if (n + 1U < HIGH_SAMPLES)
            render(&slots[(n + 1U) & 1U], HIGH_ANIMATION, n + 1U, true);
        full_wait();
        uint32_t end = dma_hw_cycles();
        metric_sample(end - frame_start);
        frame_start = end;
    }
    metric_end();
}

static void partial(unsigned n)
{
    /* Logical 40x32 corresponds to a native 32x40 rectangle. */
    const unsigned w = 32, h = 40, length = w * h * 2U;
    DmaSlot *slot = &slots[0];
    if (!dma_slot_render(slot, length)) fail(DMA_BAD_ARGUMENT);
    for (unsigned i = 0; i < length; i += 2) {
        slot->data[i] = 0xff;
        slot->data[i + 1U] = 0xe0;
    }
    if (!dma_slot_publish(slot)) fail(DMA_BAD_ARGUMENT);
    uint32_t start = dma_hw_cycles();
    start_frame(slot, 104, (n % 8U) * 40U, w, h);
    wait_frame();
    ++d->partials;
    ++bringup_display_dma.partials;
    if (metric) metric_sample(dma_hw_cycles() - start);
}

static void partials(void)
{
    set_stage(HIGH_PARTIAL);
    metric_begin(METRIC_PARTIAL, 40U * 32U * 2U);
    for (unsigned n = 0; n < 32U; ++n) partial(n);
    metric_end();
}

static void stress(void)
{
    set_stage(HIGH_STRESS);
    d->stress_status = HIGH_RUNNING;
    render(&slots[0], HIGH_ANIMATION, 0, false);
#ifdef HIGH_STRESS_TELEMETRY
    stress_begin();
    const uint64_t target = (uint64_t)job.core_hz * STRESS_SECONDS;
#else
    uint32_t mark = dma_hw_cycles();
    const uint64_t target = (uint64_t)job.core_hz * 1800U;
#endif
    for (unsigned n = 0; ; ++n) {
        unsigned slot = n & 1U, next = slot ^ 1U;
        bool check = n % 120U < 2U;
        if (check) integrity_before(slot);
#ifdef HIGH_STRESS_TELEMETRY
        uint32_t full_start = dma_hw_cycles();
#endif
        full_begin(&slots[slot]);
        render(&slots[next], HIGH_ANIMATION, n + 1U, true);
        full_wait();
#ifdef HIGH_STRESS_TELEMETRY
        stress_sample(true, full_start, dma_hw_cycles());
#endif
        ++d->stress_frames;
        if (check) integrity_after(slot);
        if (n % 120U == 119U) {
            /* The previous source is now free; the next frame uses the
               other slot. Use the free slot for the partial update. */
            if (slot != 1U) fail(DMA_INTEGRITY);
            /* Slot 0 already owns the next full image. */
            DmaSlot *small = &slots[slot];
            if (!dma_slot_render(small, 2560U)) fail(DMA_INTEGRITY);
            for (unsigned i = 0; i < 2560U; i += 2) {
                small->data[i] = 0x07;
                small->data[i + 1U] = 0xff;
            }
            if (!dma_slot_publish(small)) fail(DMA_INTEGRITY);
#ifdef HIGH_STRESS_TELEMETRY
            uint32_t partial_start = dma_hw_cycles();
#endif
            start_frame(small, 104, (n / 120U % 8U) * 40U, 32, 40);
            wait_frame();
#ifdef HIGH_STRESS_TELEMETRY
            stress_sample(false, partial_start, dma_hw_cycles());
#endif
            ++d->stress_partials;
            ++d->partials;
            ++bringup_display_dma.partials;
        }
#ifdef HIGH_STRESS_TELEMETRY
        stress_progress();
#else
        uint32_t now = dma_hw_cycles();
        d->stress_cycles += (uint32_t)(now - mark);
        mark = now;
#endif
        if (d->stress_cycles >= target) break;
        if ((n % 60U) == 0U) bringup_led_set(((n / 60U) & 1U) != 0);
    }
    bringup_led_set(false);
#ifdef HIGH_STRESS_TELEMETRY
    if (!stress_counters_valid()) fail(PERF_DMA_RESULT);
#endif
    d->stress_status = high_fps_target(d->stress_cycles, d->stress_frames, job.core_hz) ?
                       HIGH_PASS : HIGH_BELOW_TARGET;
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    d->magic = HIGH_MAGIC;
    d->version = 1;
    d->size = sizeof(*d) + sizeof(bringup_performance_clock) + sizeof(bringup_display_dma);
    d->stage = HIGH_BOOT;
    d->status = HIGH_RUNNING;
    d->idcode = bringup_device_id;
    d->reset_flags = bringup_reset_flags;
    d->requested_sck = HIGH_SCK_HZ;
    d->stress_requested = HIGH_STRESS_ENABLED;
    performance_begin();

    bringup_display_dma.magic = 0x4c444d31U;
    bringup_display_dma.version = 4;
    bringup_display_dma.v4.profile = DISPLAY_DMA_PROFILE;
    bringup_display_dma.early.dbgmcu_idcode = bringup_device_id;
    bringup_display_dma.cpu_hz = HSI_HZ;
    dma_early_enter(EARLY_STARTUP);
    if (!board_lcd_prepare_counter()) fail(DMA_CYCLE_COUNTER);
    unsigned error = board_lcd_gpio_init();
    if (error) fail(error);
    job.core_hz = board_dma_clock_init();
    if (!job.core_hz) fail(DMA_CLOCK);
    d->cpu = bringup_display_dma.cpu_hz = job.core_hz;
    d->hclk = bringup_performance_clock.hclk_hz;
    performance_validate_memory_cpu();
    performance_enable_caches();
    d->cache_flags = bringup_performance_clock.icache | (bringup_performance_clock.dcache << 1);
    bringup_display_dma.cache_mode = bringup_performance_clock.dcache;
    performance_enter(PERF_DISPLAY);
    error = dma_lcd_init();
    if (error) fail(error);
    performance_enter(PERF_DMA);
    error = board_dma_irq_start();
    if (error) fail(error);
    for (unsigned i = 0; i < 2; ++i)
        bringup_display_dma.v4.frame_base[i] = (uintptr_t)slots[i].data;
    error = board_lcd_set_rate(HIGH_SCK_HZ);
    if (error) fail(error);

    const HighClock clock = high_clock(HIGH_SCK_HZ);
    d->actual_sck = job.sck = bringup_display_dma.sck_hz;
    d->kernel = bringup_display_dma.kernel_hz;
    d->prescaler = bringup_display_dma.prescaler;
    d->mux = clock.mux;
    d->pll_m = 5;
    d->pll_n = clock.n;
    d->pll_p = clock.p;
    d->pll_q = d->pll_r = 2; /* Q/R outputs disabled in PLL2 and PLL3. */
    d->pll_vco = 5000000U * clock.n;
    if (d->actual_sck != clock.sck || d->kernel != clock.kernel || d->prescaler != clock.divisor)
        fail(DMA_CLOCK);
    bringup_stage(1);
    if (HIGH_STATIC_ENABLED) static_visual();
    visual();
    integrity();
    raw();
    transport();
    pipeline();
    partials();
    d->target_met = high_fps_target(d->metrics[METRIC_PIPELINE].elapsed,
                                   d->metrics[METRIC_PIPELINE].count, job.core_hz);
    if (HIGH_STRESS_ENABLED && d->target_met) stress();

    if (job.state != JOB_IDLE || bringup_display_dma.faults || bringup_display_dma.error_irqs ||
        d->spi_errors || d->failed || !d->integrity_checks[0] || !d->integrity_checks[1] ||
        bringup_display_dma.blocks != d->completed * 3U + d->partials ||
        bringup_display_dma.blocks != bringup_display_dma.tc_irqs ||
        bringup_display_dma.tx_bytes != (uint32_t)(d->completed * DMA_FRAME_BYTES + d->partials * 2560U))
        fail(PERF_DMA_RESULT);

    set_stage(HIGH_DONE);
    board_lcd_snapshot();
    bool pass = d->target_met && (!HIGH_STRESS_ENABLED || d->stress_status == HIGH_PASS);
    d->status = pass ? HIGH_PASS : HIGH_BELOW_TARGET;
    for (;;) bringup_stage(pass ? 7U : 6U);
}
