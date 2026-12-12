#ifndef BRINGUP_DISPLAY_HW_DIAGNOSTICS_H
#define BRINGUP_DISPLAY_HW_DIAGNOSTICS_H

#include "link.h"
#include "../display_cs/spi.h"
#include <stddef.h>

#define HW_LCD_RATE_COUNT 6U
#define HW_LCD_READ_PHASES 2U
#define HW_LCD_READ_REPEATS 2U
#define HW_LCD_READ_COUNT (HW_LCD_READ_PHASES * HW_LCD_READ_REPEATS * DISPLAY_ST_COMMANDS)
#define HW_LCD_RECT_WIDTH 40U
#define HW_LCD_RECT_HEIGHT 32U

typedef struct {
    uint32_t phase, sr, cr1, cr2, cfg1, cfg2, rcc_cr, pllckselr, pllcfgr, pll1divr;
    uint32_t spi123sel, apb2enr, chunk_requested, chunk_enqueued, gpioa_idr, gpiob_idr;
} HwLcdSnapshot;

typedef struct {
    uint32_t requested_hz, kernel_hz, prescaler, actual_hz;
    HwLcdTiming full, rect;
} HwLcdRate;

typedef struct {
    uint32_t magic, version, current_stage, requested_hz, actual_hz, kernel_hz;
    uint32_t prescaler, error, core_hz, flags, transactions, tx_bytes, full_frames;
    uint32_t rect_updates, completed_sweeps, pattern, inversion, completed_reads;
    uint32_t enabled_rates, pattern_index;
    HwLcdSnapshot snapshot;
    DisplayCsSample reads[HW_LCD_READ_COUNT];
    HwLcdRate rates[HW_LCD_RATE_COUNT];
} DisplayHardwareSpi;

_Static_assert(sizeof(HwLcdTiming) == 24U && sizeof(HwLcdRate) == 64U &&
               offsetof(DisplayHardwareSpi, snapshot) == 80U &&
               offsetof(DisplayHardwareSpi, reads) == 144U &&
               offsetof(DisplayHardwareSpi, rates) == 528U &&
               sizeof(DisplayHardwareSpi) == 912U, "SWD record layout");

extern volatile DisplayHardwareSpi bringup_display_hardware_spi;

void display_hw_clock_start(void);
void display_hw_set_rate(uint32_t kernel, uint32_t ceiling);
void display_hw_gpio_init(void);
void display_hw_gpio_mode(bool hardware);
void display_hw_save_snapshot(void);
void display_hw_abort(void);

#endif
