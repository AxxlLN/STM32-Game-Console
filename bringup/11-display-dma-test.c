#include "display_dma/diagnostics.h"
#include "display_dma/render.h"
#include "platform.h"
#ifdef PERFORMANCE_CPU_MHZ
#include "performance_clock/performance.h"
#endif

enum { MODE_FULL, MODE_STRIPS };
enum { CASE_ISOLATED = 1, CASE_PIPELINE, CASE_MOTION, CASE_DMA_PROBE, CASE_REPEAT };

#ifdef PERFORMANCE_CPU_MHZ
__attribute__((section(".performance_dma_diag")))
#endif
_Alignas(2048) volatile DisplayDmaDiagnostics bringup_display_dma;
_Alignas(DMA_LINE) static uint8_t dma_pixels[2][DMA_FRAME_BYTES];
_Static_assert(sizeof(dma_pixels) == 307200U && DMA_FRAME_BYTES % DMA_LINE == 0,
               "each DMA buffer owns whole cache lines");
static DmaSlot slots[2];
static DmaJob job;
static volatile DmaPerf *perf;

static void publish_state(void)
{
    bringup_display_dma.state = job.state;
    bringup_display_dma.slot0 = slots[0].owner;
    bringup_display_dma.slot1 = slots[1].owner;
}

static void error_pulses(void)
{
    for (unsigned i = 0; i < 2U; ++i) {
        bringup_led_set(true);
        bringup_delay(800);
        bringup_led_set(false);
        bringup_delay(250);
    }
    bringup_delay(1100);
}

static _Noreturn void stop(unsigned error)
{
    if (job.state != JOB_FAILED) (void)dma_hw_abort(error);
    bringup_display_dma.error = error;
    bringup_detail = error;
    bringup_stage_code = 0xf0U | bringup_display_dma.stage;
    publish_state();
#ifdef PERFORMANCE_CPU_MHZ
    performance_stop(error);
#else
    for (;;) error_pulses();
#endif
}

static uint32_t poll_job(void)
{
    uint32_t start = dma_hw_cycles();
    enum DmaState prior = job.state;
    dma_job_poll(&job);
    if (job.state != prior) publish_state();
    return dma_hw_cycles() - start;
}

static bool begin(unsigned x, unsigned y, unsigned w, unsigned h)
{
    uint32_t start = dma_hw_cycles();
    unsigned error = dma_job_begin(&job, x, y, w, h);
    if (perf) perf->service_cycles += dma_hw_cycles() - start;
    publish_state();
    if (error && job.state != JOB_FAILED) stop(error);
    return !error;
}

static bool send(DmaSlot *slot)
{
    uint32_t start = dma_hw_cycles();
    unsigned error = dma_job_submit(&job, slot);
    if (perf) perf->service_cycles += dma_hw_cycles() - start;
    publish_state();
    if (error && job.state != JOB_FAILED) stop(error);
    return !error;
}

static bool wait_for(enum DmaState target)
{
    uint32_t start = dma_hw_cycles();
    uint32_t service_cycles = 0;
    while (job.state != target && job.state != JOB_FAILED) {
        service_cycles += poll_job();
        if (job.state == JOB_SHIFT) {
            /* Limit APB status traffic competing with DMA. DWT is a core register. */
            uint32_t pause = dma_hw_cycles();
            while (dma_hw_cycles() - pause < job.core_hz / 250000U) {}
        }
    }
    if (perf) {
        perf->service_cycles += service_cycles;
        perf->wait_cycles += dma_hw_cycles() - start;
    }
    return job.state == target;
}

static void dma_probes(void)
{
    static const struct { unsigned width, height; } sizes[] = {{16, 1}, {32, 4}, {32, 16}};
    DmaSlot *slot = &slots[0];
    bringup_display_dma.scenario = CASE_DMA_PROBE;
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(*sizes); ++i) {
        unsigned w = sizes[i].width, h = sizes[i].height;
        bringup_display_dma.pattern = w * h * 2U;
        if (!dma_slot_render(slot, w * h * 2U)) stop(DMA_BAD_ARGUMENT);
        dma_render_solid(slot->data, w * h, 0xf800);
        if (!dma_slot_publish(slot)) stop(DMA_BAD_ARGUMENT);
        if (!begin(0, 0, w, h) || !send(slot) || !wait_for(JOB_IDLE)) stop(job.error);
        ++bringup_display_dma.early.probes_completed;
    }
}

static bool render(DmaSlot *slot, enum DmaPattern pattern, unsigned y, unsigned rows)
{
    if (!dma_slot_render(slot, rows * DMA_LCD_W * 2U)) stop(DMA_BAD_ARGUMENT);
    publish_state();
    uint32_t cycles = 0;
    for (unsigned row = 0; row < rows; ++row) {
        uint32_t start = dma_hw_cycles();
        dma_render_row(slot->data + row * DMA_LCD_W * 2U, pattern, y + row);
        cycles += dma_hw_cycles() - start;
        if (job.state == JOB_SHIFT || job.state == JOB_GUARD)
            perf->service_cycles += poll_job();
        if (job.state == JOB_FAILED) return false;
    }
    perf->generation_cycles += cycles;
    perf->generation_bytes += rows * DMA_LCD_W * 2U;
    if (!dma_slot_publish(slot)) stop(DMA_BAD_ARGUMENT);
    publish_state();
    return true;
}

#ifdef PERFORMANCE_CPU_MHZ
static uint32_t frame_hash(const uint8_t *data);
#endif

static bool isolated(unsigned rows)
{
    /* All pixels already exist before the measured interval (including in strip mode). */
    for (unsigned n = 0; n < 2; ++n) {
        enum DmaPattern pattern = n ? DRAW_GREEN : DRAW_RED;
        bringup_display_dma.pattern = pattern + 1U;
        if (!render(&slots[n], pattern, 0, rows)) return false;
    }

    for (unsigned n = 0; n < 2; ++n) {
        DmaSlot *slot = &slots[n];
        bringup_display_dma.pattern = (n ? DRAW_GREEN : DRAW_RED) + 1U;
#ifdef PERFORMANCE_CPU_MHZ
        uint32_t hash = rows == DMA_LCD_H ? frame_hash(slot->data) : 0;
#endif
        uint32_t start = dma_hw_cycles();
        if (!begin(0, 0, DMA_LCD_W, DMA_LCD_H)) return false;
        for (unsigned y = 0; y < DMA_LCD_H; y += rows) {
            /* A completed strip is immutable and can be submitted again without rendering. */
            if (y && (!dma_slot_render(slot, rows * DMA_LCD_W * 2U) || !dma_slot_publish(slot)))
                stop(DMA_BAD_ARGUMENT);
            if (!send(slot) || !wait_for(y + rows == DMA_LCD_H ? JOB_IDLE : JOB_READY)) return false;
        }

        perf->transport_cycles += dma_hw_cycles() - start;
        ++perf->isolated_frames;
        ++bringup_display_dma.frames;
        dma_early_enter(EARLY_FIRST_FRAME);
#ifdef PERFORMANCE_CPU_MHZ
        if (rows == DMA_LCD_H) {
            if (SCB->CCR & SCB_CCR_DC_Msk)
                SCB_InvalidateDCache_by_Addr(slot->data, DMA_FRAME_BYTES);
            uint32_t after = frame_hash(slot->data);
            if (after != hash) {
                dma_failed_check(0, UINT32_MAX, hash, after);
                stop(DMA_INTEGRITY);
            }
            bringup_performance_clock.frame_checked_mask |= 1U << (2U * (bringup_display_dma.stage - 1U) + n);
        }
#endif
    }
    return true;
}

static bool pipeline(unsigned rows)
{
    static const enum DmaPattern patterns[] = {
        DRAW_RED, DRAW_GREEN, DRAW_BLUE, DRAW_WHITE, DRAW_BLACK, DRAW_BARS, DRAW_CHECKER, DRAW_BLACK
    };
    unsigned strips = DMA_LCD_H / rows, count = sizeof(patterns) / sizeof(*patterns) * strips;
    uint32_t start = dma_hw_cycles();
    uint64_t elapsed = 0;
    if (!render(&slots[0], patterns[0], 0, rows)) return false;
    for (unsigned i = 0; i < count; ++i) {
        if (i % strips == 0) {
            bringup_display_dma.pattern = patterns[i / strips] + 1U;
            if (!begin(0, 0, DMA_LCD_W, DMA_LCD_H)) return false;
        }
        if (!send(&slots[i & 1U])) return false;
        if (i + 1U < count &&
            !render(&slots[(i + 1U) & 1U], patterns[(i + 1U) / strips], ((i + 1U) % strips) * rows, rows))
            return false;
        bool frame_end = (i + 1U) % strips == 0;
        if (!wait_for(frame_end ? JOB_IDLE : JOB_READY)) return false;
        if (frame_end) {
            ++bringup_display_dma.frames;
            elapsed += dma_hw_cycles() - start;
            bringup_delay(450);
            start = dma_hw_cycles();
        }
    }
    perf->pipeline_cycles += elapsed;
    perf->pipeline_frames += sizeof(patterns) / sizeof(*patterns);
    return true;
}

static bool rectangle(unsigned x, unsigned y, DmaSlot *slot, uint16_t color, bool measure)
{
    if (!dma_slot_render(slot, DMA_RECT_W * DMA_RECT_H * 2U)) stop(DMA_BAD_ARGUMENT);
    dma_render_solid(slot->data, DMA_RECT_W * DMA_RECT_H, color);
    if (!dma_slot_publish(slot)) stop(DMA_BAD_ARGUMENT);
    uint32_t start = dma_hw_cycles();
    if (!begin(x, y, DMA_RECT_W, DMA_RECT_H) || !send(slot) || !wait_for(JOB_IDLE)) return false;
    ++bringup_display_dma.partials;
    if (measure) {
        perf->rect_cycles += dma_hw_cycles() - start;
        ++perf->rect_updates;
    }
    return true;
}

static bool motion(void)
{
    bringup_display_dma.pattern = 8;
    for (unsigned i = 0; i < 10; ++i) {
        if (i && !rectangle((i - 1U) * 20U, 120, &slots[0], 0, false)) return false;
        if (!rectangle(i * 20U, 120, &slots[1], 0xffe0, true)) return false;
        bringup_delay(140);
    }
    return true;
}

static bool test_mode(unsigned rows)
{
    bringup_display_dma.scenario = CASE_ISOLATED;
    if (!isolated(rows)) return false;
    bringup_display_dma.scenario = CASE_PIPELINE;
    if (!pipeline(rows)) return false;
    bringup_display_dma.scenario = CASE_MOTION;
    return motion();
}

static void run_mode(unsigned rate_index, unsigned mode)
{
    perf = &bringup_display_dma.stats[rate_index][mode];
    perf->sck_hz = job.sck;
    perf->mode = mode;
    bringup_display_dma.mode = mode;
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        uint32_t irqs = bringup_display_dma.irq_cycles, blocks = bringup_display_dma.blocks;
        bool success = test_mode(mode == MODE_FULL ? DMA_LCD_H : DMA_STRIP_ROWS);
        perf->irq_cycles += (uint32_t)(bringup_display_dma.irq_cycles - irqs);
        perf->blocks += bringup_display_dma.blocks - blocks;
        if (success) return;
        ++perf->errors;
        if (attempt || !dma_job_recover(&job)) stop(job.error);
        slots[0].owner = slots[1].owner = SLOT_FREE;
        /* Keep the captured error and retry from a clean panel and transport. */
        error_pulses();
        unsigned err = dma_lcd_init();
        if (!err) err = board_lcd_set_rate(job.sck);
        if (err) stop(err);
        ++bringup_display_dma.recoveries;
    }
}

static uint32_t frame_hash(const uint8_t *data)
{
    uint32_t hash = 2166136261U;
    for (unsigned i = 0; i < DMA_FRAME_BYTES; ++i) hash = (hash ^ data[i]) * 16777619U;
    return hash;
}

static uint32_t completed_hash(const DmaSlot *slot)
{
    /* The entire source was cleaned at launch and was read-only during DMA.
       Only invalidate when DMA relinquished ownership, to reread actual SRAM. */
    if (slot->owner == SLOT_FREE && (SCB->CCR & SCB_CCR_DC_Msk))
        SCB_InvalidateDCache_by_Addr(slot->data, DMA_FRAME_BYTES);
    return frame_hash(slot->data);
}

static void repeat_frames(void)
{
    volatile DmaV4 *record = &bringup_display_dma.v4;
    bringup_display_dma.scenario = CASE_REPEAT;
    bringup_display_dma.pattern = DRAW_BARS + 1U;
    for (unsigned n = 0; n < 2; ++n) {
        if (DISPLAY_DMA_BUFFER && DISPLAY_DMA_BUFFER != n + 1U) continue;
        DmaSlot *slot = &slots[n];
        if (!render(slot, DRAW_BARS, 0, DMA_LCD_H)) stop(job.error);
        record->hash_before[n] = frame_hash(slot->data);
        if (SCB->CCR & SCB_CCR_DC_Msk) SCB_CleanDCache_by_Addr(slot->data, DMA_FRAME_BYTES);
        for (unsigned i = 0; i < DISPLAY_DMA_REPEAT; ++i) {
            if (i && (!dma_slot_render(slot, DMA_FRAME_BYTES) || !dma_slot_publish(slot)))
                stop(DMA_BAD_ARGUMENT);
            uint32_t start = dma_hw_cycles();
            uint32_t blocks = bringup_display_dma.blocks, irqs = bringup_display_dma.irq_cycles;
            bool success = begin(0, 0, DMA_LCD_W, DMA_LCD_H) && send(slot) && wait_for(JOB_IDLE);
            perf->irq_cycles += bringup_display_dma.irq_cycles - irqs;
            perf->blocks += bringup_display_dma.blocks - blocks;
            if (!success) {
                /* Check the source even after an error; keep the primary fault. */
                if (slot->owner == SLOT_FREE) record->hash_after[n] = completed_hash(slot);
                if (slot->owner == SLOT_FREE && record->hash_after[n] == record->hash_before[n])
                    record->checksums_verified |= 1U << n;
                ++perf->errors;
                stop(job.error);
            }
            perf->transport_cycles += dma_hw_cycles() - start;
            ++perf->isolated_frames;
            ++bringup_display_dma.frames;
            ++record->isolated_done[n];
            dma_early_enter(EARLY_FIRST_FRAME);
        }
        record->hash_after[n] = completed_hash(slot);
        if (record->hash_after[n] != record->hash_before[n]) {
            dma_failed_check(0, UINT32_MAX, record->hash_before[n], record->hash_after[n]);
            stop(DMA_INTEGRITY);
        }
        record->checksums_verified |= 1U << n;
    }
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
#ifdef PERFORMANCE_CPU_MHZ
    performance_begin();
#endif
    bringup_display_dma.magic = 0x4c444d31U; /* LDM1 */
    bringup_display_dma.version = 4;
    bringup_display_dma.v4.profile = DISPLAY_DMA_PROFILE;
    bringup_display_dma.v4.isolated_hz = DISPLAY_DMA_RATE_HZ;
    if (DISPLAY_DMA_RATE_HZ) {
        bringup_display_dma.v4.requested_slot = DISPLAY_DMA_BUFFER;
        bringup_display_dma.v4.repeats = DISPLAY_DMA_REPEAT;
    }
    bringup_display_dma.early.dbgmcu_idcode = bringup_device_id;
    bringup_display_dma.cpu_hz = HSI_HZ;
    dma_early_enter(EARLY_STARTUP);
    if (!board_lcd_prepare_counter()) stop(DMA_CYCLE_COUNTER);

    /* Match the working 10: qualify CS while the startup HSI is still the only clock. */
    unsigned error = board_lcd_gpio_init();
    if (error) stop(error);
    job.core_hz = board_dma_clock_init();
    if (!job.core_hz) stop(DMA_CLOCK);
    bringup_display_dma.cpu_hz = job.core_hz;
    if (SCB->CCR & SCB_CCR_DC_Msk) SCB_DisableDCache();
#ifdef PERFORMANCE_CPU_MHZ
    performance_validate_memory_cpu();
    performance_enable_caches();
    performance_benchmark_render(dma_pixels[0]);
    performance_enter(PERF_DISPLAY);
#endif
    error = dma_lcd_init();
    if (error) stop(error);
#ifdef PERFORMANCE_CPU_MHZ
    performance_enter(PERF_DMA);
#endif
    error = board_dma_irq_start();
    if (error) stop(error);
#ifndef PERFORMANCE_CPU_MHZ
    if (!board_dma_cache_start()) stop(DMA_SETUP);
#endif
    bringup_display_dma.cache_mode = (SCB->CCR & SCB_CCR_DC_Msk) != 0;
    slots[0].data = dma_pixels[0];
    slots[1].data = dma_pixels[1];
    for (unsigned i = 0; i < 2; ++i)
        bringup_display_dma.v4.frame_base[i] = (uintptr_t)slots[i].data;

    static const unsigned rates[] = {1000000U, 4000000U, 8000000U, 12500000U};
    for (unsigned rate = 0; rate < DMA_RATE_COUNT; ++rate) {
        if (DISPLAY_DMA_RATE_HZ && DISPLAY_DMA_RATE_HZ != rates[rate]) continue;
        bringup_display_dma.stage = rate + 1U;
        error = board_lcd_set_rate(rates[rate]);
        if (error) stop(error);
        job.sck = bringup_display_dma.sck_hz;
        bringup_stage(rate + 1U);
        if (DISPLAY_DMA_RATE_HZ) {
            perf = &bringup_display_dma.stats[rate][MODE_FULL];
            perf->sck_hz = job.sck;
            repeat_frames();
        } else {
            if (rate == 0) dma_probes();
            run_mode(rate, MODE_FULL);
            run_mode(rate, MODE_STRIPS);
        }
    }
    if (!bringup_display_dma.faults) board_lcd_snapshot();
    bringup_display_dma.pattern = bringup_display_dma.scenario = 0;
    bringup_display_dma.stage = 7;
#ifdef PERFORMANCE_CPU_MHZ
    performance_finish();
#endif
    for (;;) bringup_stage(7);
}
