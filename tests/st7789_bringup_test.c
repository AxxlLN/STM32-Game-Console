#include "display.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (0)

static uint8_t wire[153611], dc_level[153611];
static uint32_t byte_time[16], reset_time[2];
static unsigned size, elapsed, reset_edges;
static bool data_mode;

static _Noreturn void fail(const char *expression, unsigned line)
{
    fprintf(stderr, "line %u: %s\n", line, expression);
    exit(EXIT_FAILURE);
}

void bringup_delay(uint32_t ms) { elapsed += ms; }
void lcd_dc_pin(bool data) { data_mode = data; }

void lcd_reset_pin(bool high)
{
    CHECK(reset_edges < 2 && high == (reset_edges == 1));
    reset_time[reset_edges++] = elapsed;
}

_Noreturn void lcd_fail(unsigned code)
{
    fprintf(stderr, "unexpected LCD failure %u\n", code);
    exit(EXIT_FAILURE);
}

unsigned lcd_bus_write(const uint8_t *bytes, uint16_t count)
{
    CHECK(count && size + count <= sizeof(wire));
    for (unsigned i = 0; i < count; ++i) {
        if (size < sizeof(byte_time) / sizeof(*byte_time)) byte_time[size] = elapsed;
        wire[size] = bytes[i];
        dc_level[size++] = data_mode;
    }
    return 0;
}

static void check_window(unsigned offset, unsigned x, unsigned y, unsigned w, unsigned h)
{
    unsigned right = x + w - 1, bottom = y + h - 1;
    const uint8_t header[] = {
        0x2a, x >> 8, x, right >> 8, right,
        0x2b, y >> 8, y, bottom >> 8, bottom, 0x2c
    };
    for (unsigned i = 0; i < sizeof(header); ++i) {
        CHECK(wire[offset + i] == header[i]);
        CHECK(dc_level[offset + i] == (i != 0 && i != 5 && i != 10));
    }
}

static void check_pixels(unsigned offset, unsigned count, uint16_t expected)
{
    for (unsigned i = 0; i < count; ++i) {
        unsigned pos = offset + 2 * i;
        CHECK(wire[pos] == expected >> 8 && wire[pos + 1] == (expected & 255));
        CHECK(dc_level[pos] == 1 && dc_level[pos + 1] == 1);
    }
}

int main(void)
{
    const uint8_t init[] = { 1, 0x11, 0x3a, 0x55, 0x36, 0, 0x13, 0x20, 0x29 };
    const uint16_t solids[] = { 0xf800, 0x07e0, 0x001f, 0xffff, 0x0000 };
    const uint16_t bars[] = { 0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f, 0xffff, 0 };

    lcd_hardware_reset();
    lcd_init();
    CHECK(reset_edges == 2 && reset_time[1] - reset_time[0] >= 120);
    CHECK(byte_time[0] - reset_time[1] >= 120 && byte_time[1] - byte_time[0] >= 120);
    CHECK(byte_time[2] - byte_time[1] >= 120 && elapsed - byte_time[8] == 30);
    CHECK(size == sizeof(init) && bringup_lcd.commands == 7);
    for (unsigned i = 0; i < sizeof(init); ++i) {
        CHECK(wire[i] == init[i]);
        CHECK(dc_level[i] == (i == 3 || i == 5));
    }

    size = 0;
    lcd_draw_pattern(LCD_SWATCHES);
    CHECK(size == 3 * (11 + 2 * 32 * 32) && bringup_lcd.pattern_pixels == 3072);
    for (unsigned i = 0; i < 3; ++i) {
        unsigned offset = i * (11 + 2 * 32 * 32);
        check_window(offset, 16 + i * 64, 32, 32, 32);
        check_pixels(offset + 11, 32 * 32, solids[i]);
    }
    CHECK(bringup_lcd.full_frames == 0);

    for (enum LcdPattern p = LCD_RED; p <= LCD_CHECKERBOARD; ++p) {
        size = 0;
        lcd_draw_pattern(p);
        CHECK(size == 153611 && bringup_lcd.expected_pixels == 76800);
        CHECK(bringup_lcd.pattern_pixels == 76800 && bringup_lcd.pending_bytes == 0);
        check_window(0, 0, 0, 240, 320);
        for (unsigned y = 0; y < 320; ++y) {
            for (unsigned x = 0; x < 240; ++x) {
                uint16_t expected;
                if (p == LCD_BARS) expected = bars[x / 30];
                else if (p == LCD_CHECKERBOARD) expected = ((x / 16 + y / 16) % 2) * 0xffff;
                else expected = solids[p - LCD_RED];
                check_pixels(11 + 2 * (240 * y + x), 1, expected);
            }
        }
    }
    size = 0;
    lcd_set_inversion(true);
    CHECK(size == 1 && wire[0] == 0x21 && dc_level[0] == 0 && bringup_lcd.inversion == 1);
    CHECK(bringup_lcd.full_frames == 7 && bringup_lcd.completed_patterns == 8);
    CHECK(bringup_lcd.pixels == 7 * 76800 + 3072 && bringup_lcd.commands == 38);
    return 0;
}
