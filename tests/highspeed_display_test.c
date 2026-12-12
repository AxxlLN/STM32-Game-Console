#include "highspeed.h"
#include <assert.h>

static void check_dma_experiments(void)
{
    const DmaProfile *base = dma_profile(1);
    assert(base->memory_bytes == 4 && base->memory_beats == 1 && base->priority == 2);
    assert(base->dma_threshold_bytes == 16 && base->spi_frames == 1 && !base->prime_spi);
    for (unsigned id = 2; id <= 7; ++id) {
        const DmaProfile *p = dma_profile(id);
        assert(p && p->memory_bytes == base->memory_bytes);
        unsigned changed = (p->memory_beats != base->memory_beats) +
                           (p->priority != base->priority) +
                           (p->dma_threshold_bytes != base->dma_threshold_bytes) +
                           (p->spi_frames != base->spi_frames) +
                           (p->prime_spi != base->prime_spi);
        assert(changed == 1);
        assert(dma_profile_supports(p, 0x240008a0U, 61440U));
        assert(dma_profile_supports(p, 0x240260a0U + 122880U, 30720U));
        assert(dma_profile_supports(p, 0x240260a0U, 2560U));
    }
    const DmaProfile *opt = &high_optimized_dma_profile;
    assert(opt->memory_bytes == 4 && opt->memory_beats == 4 && opt->priority == 3);
    assert(opt->dma_threshold_bytes == 16 && opt->spi_frames == 1 && opt->prime_spi);
    assert(dma_profile_supports(opt, 0x240008a0U, 61440U));
    assert(dma_profile_supports(opt, 0x240260a0U + 122880U, 30720U));
    assert(dma_profile_supports(opt, 0x240260a0U, 2560U));
    DmaProfile invalid = *opt;
    invalid.dma_threshold_bytes = 8;
    assert(!dma_profile_supports(&invalid, 0x240008a0U, 61440U));
    assert(!dma_profile_supports(opt, 0x240008a4U, 61440U));
    for (unsigned status = 0; status < 8; ++status)
        assert(high_dma_half_ready(status) == (status == 2U || status == 3U || status == 5U));
}

static void check_stress_clock(void)
{
    const uint32_t hz = 480000000U, frame = 14900000U;
    const uint64_t target = (uint64_t)hz * 1800U;
    const uint32_t start = UINT32_MAX - 123U;
    uint32_t mark = start, dma_bytes = 0;
    uint64_t elapsed = 0, total_bytes = 0;
    unsigned frames = 0, wraps = 0, partials = 0;
    while (elapsed < target) {
        bool partial = ++frames % 120U == 0;
        uint32_t cycle_count = frame + (partial ? 267000U : 0U);
        uint32_t now = mark + cycle_count;
        elapsed += high_cycle_delta(mark, now);
        if (now < mark) ++wraps;
        mark = now;
        uint32_t next_bytes = dma_bytes + DMA_FRAME_BYTES + (partial ? 2560U : 0U);
        total_bytes += (uint32_t)(next_bytes - dma_bytes);
        dma_bytes = next_bytes;
        if (partial) ++partials;
    }
    assert(wraps == ((uint64_t)start + elapsed) >> 32 && wraps > 200U);
    assert(elapsed == (uint64_t)frame * frames + (uint64_t)partials * 267000U);
    assert(elapsed >= target && elapsed < target + frame + 267000U);
    assert(total_bytes == (uint64_t)DMA_FRAME_BYTES * frames + (uint64_t)partials * 2560U);
    assert(total_bytes > 2ULL * UINT32_MAX && dma_bytes == (uint32_t)total_bytes);
    assert(high_fps_target(elapsed, frames, hz));
    assert(!high_fps_target(elapsed, frames - 5000U, hz));
}

int main(void)
{
    check_dma_experiments();
    check_stress_clock();
    const uint32_t rates[] = {12500000U, 16000000U, 20000000U, 25000000U, 32000000U, 40000000U};
    for (unsigned i = 0; i < sizeof rates / sizeof *rates; ++i) {
        HighClock plan = high_clock(rates[i]);
        assert(plan.sck == rates[i] && plan.kernel == plan.sck * plan.divisor);
        assert(5000000U * plan.n == plan.kernel * plan.p);
        assert(plan.kernel <= 200000000U);
        assert(5000000U * plan.n >= 192000000U && 5000000U * plan.n <= 960000000U);
    }
    assert(high_clock(41000000U).sck == 0);
    uint8_t row[HIGH_H * 2U], other[HIGH_H * 2U];
    high_render_row(row, 0, HIGH_RED, 0);
    for (unsigned x = 0; x < HIGH_H; ++x) assert(row[x * 2U] == 0xf8 && row[x * 2U + 1] == 0);
    high_render_row(row, 0, HIGH_CHECKER1, 0);
    high_render_row(other, 1, HIGH_CHECKER1, 0);
    for (unsigned i = 0; i < sizeof row; ++i) assert(row[i] == (uint8_t)(other[i] ^ 0xffU));
    high_render_row(row, 80, HIGH_BARS, 0);
    assert(row[0] == 0 && row[1] == 0x1f);
    high_render_row(row, 319, HIGH_GRADIENT, 0);
    assert(row[0] == 0xff && row[1] == 0xff);
    high_render_row(row, 123, HIGH_RANDOM, 7);
    high_render_row(other, 123, HIGH_RANDOM, 7);
    assert(high_hash(row, sizeof row) == high_hash(other, sizeof other));
    high_render_row(other, 123, HIGH_RANDOM, 8);
    assert(high_hash(row, sizeof row) != high_hash(other, sizeof other));
    uint32_t start = UINT32_MAX - 99U, end = 100U;
    assert(end - start == 200U);
    assert(high_fps_target(15999840U, 1, 480000000U));
    assert(!high_fps_target(16000000U, 1, 480000000U));
    assert(high_fps_target(864000000000ULL, 55000, 480000000U));
    return 0;
}
