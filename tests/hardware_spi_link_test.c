#include "link.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (0)

static bool cs, dc, may_change_pins;
static unsigned selects, deselects, transfers, payload_bytes, payload_transfers, guards;
static unsigned last_payload, error_next;
static uint8_t frame[153600];

static _Noreturn void fail(const char *expr, unsigned line)
{
    fprintf(stderr, "line %u: %s\n", line, expr);
    exit(EXIT_FAILURE);
}

void hw_lcd_cs(bool selected)
{
    CHECK(selected != cs && may_change_pins);
    cs = selected;
    if (cs) ++selects;
    else ++deselects;
}

void hw_lcd_dc(bool data)
{
    CHECK(cs && may_change_pins);
    dc = data;
}

void hw_lcd_guard(void)
{
    ++guards;
    may_change_pins = true;
}

unsigned hw_lcd_transfer(const uint8_t *bytes, uint16_t count)
{
    CHECK(cs && count && count <= HW_LCD_CHUNK_MAX);
    ++transfers;
    if (dc) {
        CHECK(bytes == frame + payload_bytes);
        payload_bytes += count;
        last_payload = count;
        ++payload_transfers;
    } else {
        CHECK(count == 1);
        CHECK(*bytes == (selects == 1 ? 0x2c : 0x29));
    }
    may_change_pins = false; /* Model an output hold requirement after each chunk. */
    return error_next;
}

static void check_transactions(void)
{
    const uint8_t ramwr = 0x2c, display_on = 0x29;
    CHECK(hw_lcd_packet(true, frame, 1) == HW_LCD_BAD_WRITE);
    CHECK(hw_lcd_packet(false, &ramwr, 2) == HW_LCD_BAD_WRITE);
    CHECK(!selects && !deselects && !transfers);
    may_change_pins = true;
    CHECK(hw_lcd_packet(false, &ramwr, 1) == 0);
    /* Supply a scanline first, then an input larger than the 16-bit TSIZE range. */
    CHECK(hw_lcd_packet(true, frame, 480) == 0);
    CHECK(hw_lcd_packet(true, frame + 480, sizeof(frame) - 480) == 0);
    CHECK(selects == 1 && !deselects && hw_lcd_selected());
    CHECK(payload_transfers == 1 + (sizeof(frame) - 480 + HW_LCD_CHUNK_MAX - 1) / HW_LCD_CHUNK_MAX);
    CHECK(last_payload == (sizeof(frame) - 480) % HW_LCD_CHUNK_MAX);
    CHECK(payload_bytes == sizeof(frame));
    CHECK(hw_lcd_packet(false, &display_on, 1) == 0);
    CHECK(selects == 2 && deselects == 1 && hw_lcd_selected());
    hw_lcd_end();
    hw_lcd_end();
    CHECK(selects == deselects && !hw_lcd_selected() && !cs);
    CHECK(guards >= 7);
    error_next = 8;
    CHECK(hw_lcd_packet(false, &display_on, 1) == error_next);
    CHECK(hw_lcd_selected() && deselects == 2);
    hw_lcd_end();
}

static void check_rates(void)
{
    CHECK(hw_lcd_prescaler(64000000, 1000000) == 5);
    CHECK(hw_lcd_prescaler(64000000, 4000000) == 3);
    CHECK(hw_lcd_prescaler(64000000, 8000000) == 2);
    CHECK(hw_lcd_prescaler(100000000, 12500000) == 2);
    CHECK(hw_lcd_prescaler(64000000, 16000000) == 1);
    CHECK(hw_lcd_prescaler(100000000, 25000000) == 1);
    CHECK(hw_lcd_prescaler(64000000, 12500000) == 2); /* fall back to 8 MHz */
    CHECK(hw_lcd_prescaler(64000001, 1000000) == 6); /* do not round a faster SCK down */
    CHECK(hw_lcd_prescaler(64000000, 249999) == HW_LCD_BAD_RATE);
    CHECK(hw_lcd_prescaler(0, 1000000) == HW_LCD_BAD_RATE);
}

static void check_pixels_and_timing(void)
{
    uint8_t pixel[2];
    hw_lcd_rgb565(pixel, 0xf800);
    CHECK(pixel[0] == 0xf8 && pixel[1] == 0);
    hw_lcd_rgb565(pixel, 0x07e0);
    CHECK(pixel[0] == 0x07 && pixel[1] == 0xe0);
    hw_lcd_rgb565(pixel, 0x001f);
    CHECK(pixel[0] == 0 && pixel[1] == 0x1f);
    HwLcdTiming timing = {0};
    hw_lcd_record_timing(&timing, 123);
    hw_lcd_record_timing(&timing, 124);
    hw_lcd_record_timing(&timing, 120);
    hw_lcd_record_timing(&timing, UINT32_MAX);
    CHECK(timing.count == 4 && timing.last_cycles == UINT32_MAX);
    CHECK(timing.min_cycles == 120 && timing.max_cycles == UINT32_MAX);
    CHECK(timing.total_cycles == (uint64_t)UINT32_MAX + 367);
}

int main(void)
{
    check_transactions();
    check_rates();
    check_pixels_and_timing();
    return 0;
}
