#include "job.h"
#include "profile.h"
#include "render.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (0)
_Alignas(32) static uint8_t pixels[2][DMA_FRAME_BYTES];
static DmaSlot first = {pixels[0], 0, SLOT_FREE}, second = {pixels[1], 0, SLOT_FREE};
static bool cs, in_flight, recoverable = true;
static unsigned signals, injected, aborts, blocks, opened, closed, silence, payload;
static uint32_t cycles;
static const uint8_t *full_source;
static unsigned full_offset;

static _Noreturn void fail(const char *expr, unsigned line)
{
    fprintf(stderr, "line %u: %s\n", line, expr);
    exit(EXIT_FAILURE);
}

unsigned dma_hw_window(unsigned x, unsigned y, unsigned w, unsigned h)
{
    CHECK(!cs && !in_flight && x + w <= DMA_LCD_W && y + h <= DMA_LCD_H);
    cs = true;
    ++opened;
    return 0;
}

unsigned dma_hw_launch(const uint8_t *data, uint16_t count)
{
    CHECK(cs && !in_flight && dma_cache_span((uintptr_t)data, count));
    CHECK(count <= DMA_UNIT_MAX && count > 0);
    CHECK(first.owner == SLOT_ACTIVE || second.owner == SLOT_ACTIVE);
    if (full_source) {
        const unsigned remaining = DMA_FRAME_BYTES - full_offset;
        CHECK(data == full_source + full_offset);
        CHECK(count == (remaining < DMA_UNIT_MAX ? remaining : DMA_UNIT_MAX));
        full_offset += count;
    }
    in_flight = true;
    signals = 0;
    payload += count;
    ++blocks;
    return 0;
}

unsigned dma_hw_status(unsigned *out)
{
    CHECK(in_flight && cs);
    *out = signals;
    return injected;
}

void dma_hw_finish_block(void)
{
    CHECK(cs && in_flight && signals == (SIGNAL_TC | SIGNAL_EOT));
    in_flight = false;
    ++silence;
}

void dma_hw_close(void)
{
    CHECK(cs && !in_flight);
    cs = false;
    ++closed;
}

bool dma_hw_abort(unsigned error)
{
    CHECK(cs && error);
    ++aborts;
    if (recoverable) cs = in_flight = false;
    return recoverable;
}

uint32_t dma_hw_cycles(void) { return cycles; }

static void complete(DmaJob *job, unsigned first_signal)
{
    signals = first_signal;
    dma_job_poll(job);
    CHECK(job->state == JOB_SHIFT && cs);
    signals = SIGNAL_TC | SIGNAL_EOT;
    dma_job_poll(job);
    CHECK(job->state == JOB_GUARD && cs && in_flight);
    cycles += 2;
    dma_job_poll(job);
    CHECK(job->state == JOB_GUARD);
    cycles += 100;
    dma_job_poll(job);
}

static void prepare(DmaSlot *slot, uint32_t length)
{
    CHECK(dma_slot_render(slot, length));
    CHECK(!dma_slot_render(slot, length));
    CHECK(dma_slot_publish(slot));
    CHECK(!dma_slot_publish(slot));
}

static void check_profiles(void)
{
    const DmaProfile *control = dma_profile(0), *word = dma_profile(1);
    CHECK(control->memory_bytes == 1 && control->memory_beats == 1 && control->priority == 2);
    CHECK(word->memory_bytes == 4 && word->memory_beats == 1 && word->dma_threshold_bytes == 16);
    CHECK(dma_profile(2)->memory_beats == 4);
    CHECK(dma_profile(3)->priority == 3);
    CHECK(dma_profile(4)->dma_threshold_bytes == 8);
    CHECK(dma_profile(5)->spi_frames == 4 && dma_profile(6)->spi_frames == 8);
    CHECK(dma_profile(7)->prime_spi);
    const unsigned sizes[] = {32, 256, 1024, 2560, DMA_STRIP_BYTES, DMA_UNIT_MAX, 30720};
    for (unsigned p = 0; p < DMA_PROFILE_COUNT; ++p)
        for (unsigned n = 0; n < sizeof sizes / sizeof sizes[0]; ++n)
            for (unsigned slot = 0; slot < 2; ++slot)
                CHECK(dma_profile_supports(dma_profile(p), (uintptr_t)pixels[slot], sizes[n]));
    DmaProfile invalid = *dma_profile(2);
    invalid.dma_threshold_bytes = 8;
    CHECK(!dma_profile_supports(&invalid, (uintptr_t)pixels[0], 32));
    CHECK(!dma_profile_supports(dma_profile(2), (uintptr_t)pixels[0] + 4, 32));
    CHECK(!dma_profile_supports(word, (uintptr_t)pixels[0], 33));
    CHECK(!dma_profile_supports(dma_profile(6), (uintptr_t)pixels[0], 36));
    CHECK(!dma_profile_supports(word, (uintptr_t)pixels[0], DMA_FRAME_BYTES));
    CHECK(dma_profile(DMA_PROFILE_COUNT) == NULL);

    /* RM0433 Table 112: DMA unpacks the low byte of each LE word first. */
    const uint8_t wire[] = {0xf8, 0x00, 0x07, 0xe0};
    uint32_t packed = 0xe00700f8U;
    for (unsigned byte = 0; byte < sizeof wire; ++byte)
        CHECK((uint8_t)(packed >> (8U * byte)) == wire[byte]);
}

int main(void)
{
    check_profiles();
    CHECK(dma_stream_error(0x01) == DMA_FIFO_ERROR);
    CHECK(dma_stream_error(0x0d) == DMA_STREAM);
    CHECK(dma_stream_error(0x30) == 0);
    CHECK(dma_cache_span((uintptr_t)pixels[0], DMA_FRAME_BYTES));
    CHECK(!dma_cache_span((uintptr_t)pixels[0] + 1, 32));
    CHECK(!dma_cache_span((uintptr_t)pixels[0], 31));
    CHECK(!dma_cache_span((uintptr_t)pixels[0], 0));
    CHECK(!dma_cache_span(UINTPTR_MAX - 31, 32));
    DmaJob job = {.core_hz = 64000000, .sck = 12500000};
    CHECK(dma_job_begin(&job, UINT32_MAX, 0, 1, 1) == DMA_BAD_ARGUMENT);
    CHECK(dma_job_begin(&job, 0, 0, 1, 1) == DMA_BAD_ARGUMENT);
    prepare(&first, DMA_FRAME_BYTES);
    CHECK(dma_job_submit(&job, &first) == DMA_BUSY);
    CHECK(dma_job_begin(&job, 0, 0, 240, 320) == 0);
    full_source = first.data;
    CHECK(dma_job_submit(&job, &first) == 0);
    CHECK(dma_job_begin(&job, 0, 0, 240, 320) == DMA_BUSY);
    CHECK(job.block == 61440U && !dma_slot_render(&first, 32));
    prepare(&second, DMA_STRIP_BYTES); /* The other slot can render during DMA. */
    CHECK(dma_job_submit(&job, &second) == DMA_BUSY);
    complete(&job, SIGNAL_TC);
    CHECK(cs && first.owner == SLOT_ACTIVE && blocks == 2 && job.block == 61440U);
    complete(&job, SIGNAL_EOT);
    CHECK(cs && first.owner == SLOT_ACTIVE && blocks == 3 && job.block == 30720U);
    complete(&job, SIGNAL_TC);
    CHECK(!cs && first.owner == SLOT_FREE && job.state == JOB_IDLE && opened == 1 && closed == 1);
    CHECK(payload == DMA_FRAME_BYTES && silence == 3 && full_offset == DMA_FRAME_BYTES);
    full_source = NULL;

    CHECK(dma_job_begin(&job, 0, 0, 240, 64) == 0);
    CHECK(dma_job_submit(&job, &second) == 0);
    complete(&job, SIGNAL_TC);
    CHECK(cs && job.state == JOB_READY && second.owner == SLOT_FREE);
    prepare(&first, DMA_STRIP_BYTES);
    CHECK(dma_job_submit(&job, &first) == 0);
    complete(&job, SIGNAL_TC);
    CHECK(!cs && closed == 2);

    prepare(&first, DMA_STRIP_BYTES);
    CHECK(dma_job_begin(&job, 0, 0, 240, 32) == 0);
    CHECK(dma_job_submit(&job, &first) == 0);
    cycles += job.timeout_cycles;
    dma_job_poll(&job);
    CHECK(job.state == JOB_FAILED && job.error == DMA_TIMEOUT && first.owner == SLOT_FREE);
    CHECK(dma_job_recover(&job) && !cs && aborts == 1);

    prepare(&first, DMA_STRIP_BYTES);
    CHECK(dma_job_begin(&job, 0, 0, 240, 32) == 0);
    CHECK(dma_job_submit(&job, &first) == 0);
    injected = dma_stream_error(0x01);
    signals = SIGNAL_TC | SIGNAL_EOT;
    dma_job_poll(&job);
    CHECK(job.state == JOB_FAILED && job.error == DMA_FIFO_ERROR && closed == 2);
    CHECK(first.owner == SLOT_FREE && dma_job_recover(&job) && !cs && aborts == 2);
    injected = 0;

    prepare(&first, DMA_STRIP_BYTES);
    CHECK(dma_job_begin(&job, 0, 0, 240, 32) == 0);
    CHECK(dma_job_submit(&job, &first) == 0);
    recoverable = false;
    injected = DMA_STREAM;
    dma_job_poll(&job);
    CHECK(job.state == JOB_FAILED && job.error == DMA_STREAM && aborts == 3);
    CHECK(first.owner == SLOT_ACTIVE && !dma_slot_render(&first, 32) && !dma_job_recover(&job));

    uint8_t row[480];
    dma_render_row(row, DRAW_BARS, 0);
    CHECK(row[0] == 0xf8 && row[1] == 0 && row[60] == 0x07 && row[61] == 0xe0);
    dma_render_row(row, DRAW_CHECKER, 16);
    CHECK(row[0] == 0xff && row[1] == 0xff && row[32] == 0 && row[33] == 0);
    return 0;
}
