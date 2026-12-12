#include "diagnostics.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (0)
static unsigned clock_hz, since_reset, index, mark_count, error_at = 99;

static const struct {
    unsigned time, op, length;
    uint8_t data[4];
    bool keep;
} expected[] = {
    {0, 0x01, 0, {0}, false},
    {150, 0x11, 0, {0}, false},
    {300, 0x36, 1, {0x00}, false}, {300, 0x3a, 1, {0x55}, false},
    {300, 0x26, 1, {0x01}, false}, {300, 0x38, 0, {0}, false},
    {300, 0x34, 0, {0}, false}, {300, 0x13, 0, {0}, false},
    {300, 0x20, 0, {0}, false}, {300, 0x29, 0, {0}, false},
    {330, 0x2a, 4, {0, 16, 0, 55}, false},
    {330, 0x2b, 4, {0, 40, 0, 71}, false},
    {330, 0x2c, 0, {0}, true},
    {330, 0x2a, 4, {0, 0, 0, 239}, false},
    {330, 0x2b, 4, {0, 0, 1, 63}, false},
    {330, 0x2c, 0, {0}, true},
};

static _Noreturn void fail(const char *expr, unsigned line)
{
    fprintf(stderr, "line %u: %s\n", line, expr);
    exit(EXIT_FAILURE);
}

unsigned board_lcd_set_rate(unsigned hz)
{
    clock_hz = hz;
    return 0;
}

void board_lcd_reset(void)
{
    CHECK(clock_hz == 1000000U);
    CHECK(mark_count == 1);
    since_reset = 0;
}

void dma_early_enter(enum DmaEarlyStage stage)
{
    CHECK((mark_count == 0 && stage == EARLY_LCD_RESET) ||
          (mark_count == 1 && stage == EARLY_LCD_COMMANDS));
    ++mark_count;
}

void bringup_delay(uint32_t ms) { since_reset += ms; }

unsigned board_lcd_command(uint8_t op, const uint8_t *data, unsigned length, bool keep)
{
    CHECK(index < sizeof(expected) / sizeof(*expected));
    CHECK(expected[index].time == since_reset && expected[index].op == op);
    CHECK(expected[index].length == length && expected[index].keep == keep);
    for (unsigned i = 0; i < length; ++i) CHECK(expected[index].data[i] == data[i]);
    return index++ == error_at ? DMA_SPI : 0;
}

int main(void)
{
    CHECK(dma_lcd_init() == 0 && since_reset == 330 && index == 10);
    CHECK(mark_count == 2);
    CHECK(dma_hw_window(16, 40, 40, 32) == 0 && index == 13);
    CHECK(dma_hw_window(0, 0, 240, 320) == 0 && index == 16);
    index = error_at = 10;
    CHECK(dma_hw_window(16, 40, 40, 32) == DMA_SPI && index == 11);
    return 0;
}
