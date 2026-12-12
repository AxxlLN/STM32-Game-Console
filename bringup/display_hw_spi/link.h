#ifndef BRINGUP_DISPLAY_HW_LINK_H
#define BRINGUP_DISPLAY_HW_LINK_H

#include <stdbool.h>
#include <stdint.h>

#define HW_LCD_CHUNK_MAX 4096U /* <=32.768 ms on the lowest SCK. TSIZE is 16 bits. */

enum { HW_LCD_BAD_WRITE = 0x43, HW_LCD_BAD_RATE = 0xff };

typedef struct {
    uint32_t count, last_cycles, min_cycles, max_cycles;
    uint64_t total_cycles;
} HwLcdTiming;

uint8_t hw_lcd_prescaler(uint32_t kernel, uint32_t ceiling);
void hw_lcd_record_timing(volatile HwLcdTiming *timing, uint32_t elapsed);
void hw_lcd_rgb565(uint8_t *bytes, uint16_t color);
unsigned hw_lcd_packet(bool data, const uint8_t *bytes, uint32_t count);
void hw_lcd_end(void);
bool hw_lcd_selected(void);

/* Hooks supplied by the board or the native test. Transfers return after SCK is idle. */
void hw_lcd_cs(bool selected);
void hw_lcd_dc(bool data);
void hw_lcd_guard(void);
unsigned hw_lcd_transfer(const uint8_t *bytes, uint16_t count);

#endif
