#include "highspeed.h"

const DmaProfile high_optimized_dma_profile = {4, 4, 3, 16, 1, true};

bool high_dma_half_ready(unsigned fifo_status)
{
    /* RM0433 DMA_SxFCR FS: half to <3/4, 3/4 to <full, or full. */
    return fifo_status == 2U || fifo_status == 3U || fifo_status == 5U;
}

HighClock high_clock(uint32_t sck)
{
    /* HSE /5 = 5 MHz. PLL2 is fixed at 640/10; PLL3 uses its P output. */
    switch (sck) {
    case 12500000U: return (HighClock){sck, 100000000U, 80, 4, 8, 2};
    case 16000000U: return (HighClock){sck, 64000000U, 128, 10, 4, 1};
    case 20000000U: return (HighClock){sck, 80000000U, 64, 4, 4, 2};
    case 25000000U: return (HighClock){sck, 100000000U, 80, 4, 4, 2};
    case 32000000U: return (HighClock){sck, 128000000U, 128, 5, 4, 2};
    case 40000000U: return (HighClock){sck, 160000000U, 128, 4, 4, 2};
    default: return (HighClock){0};
    }
}

static uint16_t rgb(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static uint16_t pixel(unsigned x, unsigned y, enum HighPattern pattern, uint32_t frame)
{
    static const uint16_t colors[] = {0xf800, 0x07e0, 0x001f, 0xffff, 0};
    static const uint16_t bars[] = {0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f, 0xffff, 0};
    switch (pattern) {
    case HIGH_RED: case HIGH_GREEN: case HIGH_BLUE: case HIGH_WHITE: case HIGH_BLACK:
        return colors[pattern];
    case HIGH_BARS: return bars[x / 40U];
    case HIGH_HLINES: return y % 8U == 0 ? 0xffffU : 0;
    case HIGH_VLINES: return x % 8U == 0 ? 0xffffU : 0;
    case HIGH_CHECKER1: return (x ^ y) & 1U ? 0xffffU : 0;
    case HIGH_CHECKER8: return ((x ^ y) >> 3) & 1U ? 0xffffU : 0;
    case HIGH_GRADIENT: return rgb(x * 31U / 319U, y * 63U / 239U, (x + y) * 31U / 558U);
    case HIGH_RANDOM: {
        uint32_t value = (x + y * HIGH_W + frame * 769U) ^ 0xb5321995U;
        value ^= value >> 16;
        value *= 0x7feb352dU;
        return (uint16_t)(value ^ (value >> 15));
    }
    case HIGH_RECT:
        return x - (frame % 15U) * 19U < 40U && y >= 100U && y < 140U ? 0xffe0U : 0;
    case HIGH_ANIMATION:
        /* RGB565 ramps plus a once-per-frame moving vertical reference. */
        return (x - (frame * 3U) % HIGH_W < 3U) ? 0xffffU :
               rgb((x + frame) >> 2 & 31U, (y + frame) >> 1 & 63U, (x ^ y ^ frame) & 31U);
    }
    return 0;
}

void high_render_row(uint8_t *row, unsigned native_y, enum HighPattern pattern, uint32_t frame)
{
    /* Native GRAM remains 240 columns x 320 rows. Generate landscape directly
       in the physical transfer order, with no MADCTL change or transpose pass. */
    for (unsigned native_x = 0; native_x < HIGH_H; ++native_x) {
        uint16_t color = pixel(native_y, HIGH_H - 1U - native_x, pattern, frame);
        *row++ = color >> 8;
        *row++ = color;
    }
}

uint32_t high_hash(const uint8_t *data, unsigned count)
{
    uint32_t hash = 2166136261U;
    for (unsigned i = 0; i < count; ++i) hash = (hash ^ data[i]) * 16777619U;
    return hash;
}

bool high_fps_target(uint64_t elapsed, unsigned frames, uint32_t core)
{
    /* ns bound enforces the requested <=33.333 ms even at rounding boundary. */
    return frames && elapsed && elapsed * 1000000ULL <= (uint64_t)frames * core * 33333U;
}
