#include "diagnostics.h"

void bringup_delay(uint32_t ms);

static unsigned reg(uint8_t command, uint8_t parameter, unsigned count)
{
    return board_lcd_command(command, &parameter, count, false);
}

unsigned dma_lcd_init(void)
{
    /* Same write sequence as the physically tested 10 INVOFF sweep. */
    unsigned error = board_lcd_set_rate(1000000U);
    if (error) return error;
    dma_early_enter(EARLY_LCD_RESET);
    board_lcd_reset();
    dma_early_enter(EARLY_LCD_COMMANDS);
    if ((error = reg(0x01, 0, 0))) return error;
    bringup_delay(150);
    if ((error = reg(0x11, 0, 0))) return error;
    bringup_delay(150);
    if ((error = reg(0x36, 0x00, 1)) || (error = reg(0x3a, 0x55, 1)) ||
        (error = reg(0x26, 0x01, 1)) || (error = reg(0x38, 0, 0)) ||
        (error = reg(0x34, 0, 0)) || (error = reg(0x13, 0, 0)) ||
        (error = reg(0x20, 0, 0)) || (error = reg(0x29, 0, 0))) return error;
    bringup_delay(30);
    return 0;
}

unsigned dma_hw_window(unsigned x, unsigned y, unsigned w, unsigned h)
{
    unsigned last_x = x + w - 1U, last_y = y + h - 1U;
    const uint8_t cols[] = {x >> 8, x, last_x >> 8, last_x};
    const uint8_t rows[] = {y >> 8, y, last_y >> 8, last_y};
    unsigned error = board_lcd_command(0x2a, cols, sizeof(cols), false);
    if (!error) error = board_lcd_command(0x2b, rows, sizeof(rows), false);
    if (!error) error = board_lcd_command(0x2c, NULL, 0, true);
    return error;
}
