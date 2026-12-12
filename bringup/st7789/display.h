#ifndef BRINGUP_ST7789_DISPLAY_H
#define BRINGUP_ST7789_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#define LCD_WIDTH 240U
#define LCD_HEIGHT 320U
#define LCD_FRAME_PIXELS (LCD_WIDTH * LCD_HEIGHT)
#define LCD_RESET (1U << 0)
#define LCD_DC (1U << 1)
#define LCD_SCK (1U << 5)
#define LCD_MOSI (1U << 7)

enum LcdPattern {
    LCD_SWATCHES = 1, LCD_RED, LCD_GREEN, LCD_BLUE, LCD_WHITE, LCD_BLACK,
    LCD_BARS, LCD_CHECKERBOARD
};

enum LcdError { LCD_BAD_WINDOW = 32, LCD_BAD_PIXEL_COUNT, LCD_BAD_PATTERN, LCD_BAD_BITBANG_CLOCK };

typedef struct {
    uint32_t signature, transport, stage, error;
    uint32_t commands, bytes, pixels, full_frames;
    uint32_t pattern, expected_pixels, pattern_pixels, inversion;
    uint32_t last_command, dc, pending_bytes, completed_patterns;
} LcdDiagnostics;

_Static_assert(sizeof(LcdDiagnostics) == 64U, "SWD diagnostic layout");

extern volatile LcdDiagnostics bringup_lcd;
extern const uint32_t lcd_transport; /* 1: SPI1, 2: GPIO */
void lcd_bus_init(void);
unsigned lcd_bus_write(const uint8_t *bytes, uint16_t count);
void lcd_reset_pin(bool high);
void lcd_dc_pin(bool data);
void bringup_delay(uint32_t ms);
_Noreturn void lcd_fail(unsigned code);

void lcd_write_command(uint8_t cmd);
void lcd_write_data(const uint8_t *data, uint16_t count);
void lcd_hardware_reset(void);
void lcd_init(void);
void lcd_set_inversion(bool enabled);
void lcd_set_address_window(uint16_t x, uint16_t y, uint16_t width, uint16_t height);
void lcd_fill_color(uint16_t color);
void lcd_draw_pattern(enum LcdPattern pattern);

#endif
