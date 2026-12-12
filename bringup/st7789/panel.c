#include "display.h"

volatile LcdDiagnostics bringup_lcd;

static void write(bool dc, const uint8_t *data, uint16_t count)
{
    bringup_lcd.dc = dc;
    bringup_lcd.pending_bytes = count;
    lcd_dc_pin(dc);
    unsigned error = lcd_bus_write(data, count);
    if (error) lcd_fail(error);
    bringup_lcd.bytes += count;
    bringup_lcd.pending_bytes = 0;
}

void lcd_write_command(uint8_t cmd)
{
    bringup_lcd.last_command = cmd;
    write(false, &cmd, 1);
    ++bringup_lcd.commands;
}

void lcd_write_data(const uint8_t *data, uint16_t count)
{
    write(true, data, count);
}

static void command_byte(uint8_t cmd, uint8_t param)
{
    lcd_write_command(cmd);
    lcd_write_data(&param, 1);
}

void lcd_hardware_reset(void)
{
    lcd_reset_pin(false);
    bringup_delay(160); /* Supply-settle interval and hardware reset pulse. */
    lcd_reset_pin(true);
    bringup_delay(150);
}

void lcd_set_inversion(bool enabled)
{
    lcd_write_command(enabled ? 0x21 : 0x20);
    bringup_lcd.inversion = enabled;
}

void lcd_init(void)
{
    lcd_write_command(0x01); /* SWRESET. Reset defaults start in Sleep In. */
    bringup_delay(150);
    lcd_write_command(0x11); /* SLPOUT */
    bringup_delay(150);
    command_byte(0x3a, 0x55); /* COLMOD: RGB565 on the MCU interface. */
    command_byte(0x36, 0x00); /* MADCTL: portrait, RGB, no axis exchange. */
    lcd_write_command(0x13); /* NORON */
    lcd_set_inversion(false);
    lcd_write_command(0x29); /* DISPON */
    bringup_delay(30);
}

static void address(uint8_t cmd, uint16_t first, uint16_t length)
{
    uint16_t last = first + length - 1U;
    uint8_t params[] = { first >> 8, first & 255U, last >> 8, last & 255U };
    lcd_write_command(cmd);
    lcd_write_data(params, sizeof(params));
}

void lcd_set_address_window(uint16_t x, uint16_t y, uint16_t width, uint16_t height)
{
    if (!width || !height || (unsigned)x + width > LCD_WIDTH || (unsigned)y + height > LCD_HEIGHT)
        lcd_fail(LCD_BAD_WINDOW);
    address(0x2a, x, width);
    address(0x2b, y, height);
    lcd_write_command(0x2c);
}

static uint16_t pattern_color(enum LcdPattern pattern, uint16_t color, unsigned x, unsigned y)
{
    static const uint16_t bars[] = { 0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f, 0xffff, 0x0000 };
    if (pattern == LCD_BARS) return bars[x / (LCD_WIDTH / 8U)];
    if (pattern == LCD_CHECKERBOARD) return ((x / 16U + y / 16U) & 1U) ? 0xffffU : 0U;
    return color;
}

static void rectangle(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      enum LcdPattern pattern, uint16_t color)
{
    /* One scanline of RGB565 wire bytes. No persistent image buffer. */
    uint8_t line[2U * LCD_WIDTH];
    lcd_set_address_window(x, y, w, h);
    for (unsigned row = 0; row < h; ++row) {
        for (unsigned col = 0; col < w; ++col) {
            uint16_t value = pattern_color(pattern, color, col, row);
            line[2U * col] = value >> 8;
            line[2U * col + 1U] = value & 255U;
        }
        lcd_write_data(line, 2U * w);
        bringup_lcd.pattern_pixels += w;
        bringup_lcd.pixels += w;
    }
}

void lcd_fill_color(uint16_t color)
{
    rectangle(0, 0, LCD_WIDTH, LCD_HEIGHT, LCD_RED, color);
}

void lcd_draw_pattern(enum LcdPattern pattern)
{
    static const uint16_t solid[] = { 0xf800, 0x07e0, 0x001f, 0xffff, 0x0000 };
    bringup_lcd.pattern = pattern;
    bringup_lcd.pattern_pixels = 0;
    bringup_lcd.expected_pixels = pattern == LCD_SWATCHES ? 3U * 32U * 32U : LCD_FRAME_PIXELS;

    switch (pattern) {
    case LCD_SWATCHES:
        for (unsigned i = 0; i < 3U; ++i)
            rectangle(16U + i * 64U, 32, 32, 32, LCD_SWATCHES, solid[i]);
        break;
    case LCD_RED: case LCD_GREEN: case LCD_BLUE: case LCD_WHITE: case LCD_BLACK:
        lcd_fill_color(solid[pattern - LCD_RED]);
        break;
    case LCD_BARS: case LCD_CHECKERBOARD:
        rectangle(0, 0, LCD_WIDTH, LCD_HEIGHT, pattern, 0);
        break;
    default:
        lcd_fail(LCD_BAD_PATTERN);
    }

    if (bringup_lcd.pattern_pixels != bringup_lcd.expected_pixels) lcd_fail(LCD_BAD_PIXEL_COUNT);
    if (bringup_lcd.expected_pixels == LCD_FRAME_PIXELS) ++bringup_lcd.full_frames;
    ++bringup_lcd.completed_patterns;
}
