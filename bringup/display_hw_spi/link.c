#include "link.h"

_Static_assert(HW_LCD_CHUNK_MAX <= UINT16_MAX, "chunk must fit TSIZE");
static bool selected, data_mode;

uint8_t hw_lcd_prescaler(uint32_t kernel, uint32_t ceiling)
{
    if (!kernel || !ceiling) return HW_LCD_BAD_RATE;
    for (unsigned code = 0; code < 8U; ++code) {
        unsigned divisor = 2U << code;
        uint32_t rounded_up = (kernel >> (code + 1U)) + ((kernel & (divisor - 1U)) != 0);
        if (rounded_up <= ceiling) return code;
    }
    return HW_LCD_BAD_RATE;
}

void hw_lcd_record_timing(volatile HwLcdTiming *timing, uint32_t elapsed)
{
    if (!timing->count || elapsed < timing->min_cycles) timing->min_cycles = elapsed;
    if (elapsed > timing->max_cycles) timing->max_cycles = elapsed;
    timing->last_cycles = elapsed;
    timing->total_cycles += elapsed;
    ++timing->count;
}

void hw_lcd_rgb565(uint8_t *bytes, uint16_t color)
{
    bytes[0] = color >> 8;
    bytes[1] = color & 0xffU;
}

bool hw_lcd_selected(void)
{
    return selected;
}

void hw_lcd_end(void)
{
    if (selected) {
        hw_lcd_guard();
        hw_lcd_cs(false);
        selected = false;
        hw_lcd_guard();
    }
}

unsigned hw_lcd_packet(bool data, const uint8_t *bytes, uint32_t count)
{
    if (!count || (data && !selected) || (!data && count != 1U)) return HW_LCD_BAD_WRITE;
    if (!data) {
        hw_lcd_end();
        hw_lcd_cs(true);
        selected = true;
        hw_lcd_guard();
        hw_lcd_dc(false);
        data_mode = false;
        hw_lcd_guard();
    } else if (!data_mode) {
        hw_lcd_guard();
        hw_lcd_dc(true);
        data_mode = true;
        hw_lcd_guard();
    }
    while (count) {
        uint16_t n = count > HW_LCD_CHUNK_MAX ? HW_LCD_CHUNK_MAX : count;
        unsigned error = hw_lcd_transfer(bytes, n);
        if (error) return error;
        bytes += n;
        count -= n;
    }
    return 0;
}
