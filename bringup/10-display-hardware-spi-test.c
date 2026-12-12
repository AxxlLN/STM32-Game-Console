#include "display_hw_spi/diagnostics.h"
#include "platform.h"
#include "st7789/display.h"

#define RECT_STEPS 12U
#define SAFE_KERNEL 64000000U
#define SAFE_SCK 1000000U

#ifndef DISPLAY_SPI_EXPERIMENTAL
#define DISPLAY_SPI_EXPERIMENTAL 0
#endif

enum { STANDARD_RATES = 4, MOTION_PATTERN = 9, RECT_COLOR = 0xffe0 };
static const struct {
    uint32_t requested_hz, kernel_hz;
} rates[HW_LCD_RATE_COUNT] = {
    { 1000000U,  SAFE_KERNEL }, { 4000000U,  SAFE_KERNEL },
    { 8000000U,  SAFE_KERNEL }, {12500000U, 100000000U },
    {16000000U,  SAFE_KERNEL }, {25000000U, 100000000U }
};

volatile DisplayHardwareSpi bringup_display_hardware_spi;
static bool data_phase;

_Noreturn void lcd_fail(unsigned code)
{
    display_hw_save_snapshot();
    __DMB();
    bringup_display_hardware_spi.error = code;
    bringup_detail = code;
    bringup_stage_code = 0xf0U | bringup_display_hardware_spi.current_stage;
    display_hw_abort();
    for (;;) {
        for (unsigned i = 0; i < 2U; ++i) {
            bringup_led_set(true);
            bringup_delay(800);
            bringup_led_set(false);
            bringup_delay(250);
        }
        bringup_delay(1100);
    }
}

void lcd_dc_pin(bool data)
{
    data_phase = data;
}

unsigned lcd_bus_write(const uint8_t *bytes, uint16_t count)
{
    return hw_lcd_packet(data_phase, bytes, count);
}

static void command(uint8_t opcode)
{
    lcd_write_command(opcode);
    hw_lcd_end();
}

static void param(uint8_t opcode, uint8_t value)
{
    lcd_write_command(opcode);
    lcd_write_data(&value, 1);
    hw_lcd_end();
}

static void capture_registers(unsigned phase)
{
    display_hw_gpio_mode(false);
    for (unsigned repeat = 0; repeat < HW_LCD_READ_REPEATS; ++repeat) {
        for (unsigned i = 0; i < DISPLAY_ST_COMMANDS; ++i) {
            unsigned index = (phase * HW_LCD_READ_REPEATS + repeat) * DISPLAY_ST_COMMANDS + i;
            cs_read_register(&cs_read_commands[i], true, &bringup_display_hardware_spi.reads[index]);
            __DMB();
            bringup_display_hardware_spi.completed_reads = index + 1;
        }
    }
    display_hw_gpio_mode(true);
}

static void prepare_panel(bool inverted)
{
    bringup_display_hardware_spi.current_stage = 0;
    bringup_display_hardware_spi.completed_reads = 0;
    bringup_display_hardware_spi.inversion = inverted;
    display_hw_set_rate(SAFE_KERNEL, SAFE_SCK);
    lcd_hardware_reset();
    capture_registers(0);

    /* Match the 09 ST7789V write sequence with profile_mask == 0. */
    command(0x01);
    bringup_delay(150);
    command(0x11);
    bringup_delay(150);
    param(0x36, 0x00);
    param(0x3a, 0x55);
    param(0x26, 0x01);
    command(0x38);
    command(0x34);
    command(0x13);
    command(inverted ? 0x21 : 0x20);
    command(0x29);
    bringup_delay(30);
    capture_registers(1);
}

static void full_frame(volatile HwLcdRate *rate, enum LcdPattern pattern)
{
    bringup_display_hardware_spi.pattern = pattern;
    uint32_t start = DWT->CYCCNT;
    lcd_draw_pattern(pattern);
    hw_lcd_end();
    uint32_t elapsed = DWT->CYCCNT - start;
    hw_lcd_record_timing(&rate->full, elapsed);
    ++bringup_display_hardware_spi.full_frames;
}

static void rectangle(unsigned x, unsigned y, const uint8_t *row, volatile HwLcdTiming *timing)
{
    uint32_t start = DWT->CYCCNT;
    lcd_set_address_window(x, y, HW_LCD_RECT_WIDTH, HW_LCD_RECT_HEIGHT);
    for (unsigned i = 0; i < HW_LCD_RECT_HEIGHT; ++i) lcd_write_data(row, HW_LCD_RECT_WIDTH * 2U);
    hw_lcd_end();
    uint32_t elapsed = DWT->CYCCNT - start;
    if (timing) hw_lcd_record_timing(timing, elapsed);
    ++bringup_display_hardware_spi.rect_updates;
}

static void animate(volatile HwLcdRate *rate)
{
    uint8_t color[HW_LCD_RECT_WIDTH * 2U], black[HW_LCD_RECT_WIDTH * 2U];
    for (unsigned i = 0; i < HW_LCD_RECT_WIDTH; ++i) {
        hw_lcd_rgb565(color + 2U * i, RECT_COLOR);
        hw_lcd_rgb565(black + 2U * i, 0);
    }
    full_frame(rate, LCD_BLACK);
    bringup_display_hardware_spi.pattern = MOTION_PATTERN;
    unsigned previous_x = 0, previous_y = 0;
    for (unsigned step = 0; step < RECT_STEPS; ++step) {
        unsigned x = step * 17U, y = 100U + (step % 4U) * 10U;
        bringup_display_hardware_spi.pattern_index = step + 1;
        if (step) rectangle(previous_x, previous_y, black, NULL);
        rectangle(x, y, color, &rate->rect);
        bringup_delay(150);
        previous_x = x;
        previous_y = y;
    }
    bringup_display_hardware_spi.pattern_index = 0;
}

static void run_rate(unsigned index)
{
    volatile HwLcdRate *rate = &bringup_display_hardware_spi.rates[index];
    bringup_display_hardware_spi.current_stage = index + 1;
    display_hw_set_rate(rates[index].kernel_hz, rates[index].requested_hz);
    rate->prescaler = bringup_display_hardware_spi.prescaler;
    rate->actual_hz = bringup_display_hardware_spi.actual_hz;
    display_hw_save_snapshot();
    bringup_stage(index + 1);
    for (enum LcdPattern pattern = LCD_RED; pattern <= LCD_CHECKERBOARD; ++pattern) {
        full_frame(rate, pattern);
        bringup_delay(1100);
    }
    animate(rate);
    bringup_display_hardware_spi.pattern = 0;
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    bringup_display_hardware_spi.magic = 0x4c535031U; /* LSP1 */
    bringup_display_hardware_spi.version = 1;
    bringup_display_hardware_spi.core_hz = HSI_HZ;
    bringup_display_hardware_spi.flags = DISPLAY_SPI_EXPERIMENTAL ? 1U : 0U;
    unsigned count = DISPLAY_SPI_EXPERIMENTAL ? HW_LCD_RATE_COUNT : STANDARD_RATES;
    bringup_display_hardware_spi.enabled_rates = count;
    for (unsigned i = 0; i < HW_LCD_RATE_COUNT; ++i) {
        bringup_display_hardware_spi.rates[i].requested_hz = rates[i].requested_hz;
        bringup_display_hardware_spi.rates[i].kernel_hz = rates[i].kernel_hz;
    }
    display_hw_clock_start();
    display_hw_gpio_init();

    for (unsigned sweep = 0; sweep < 2U; ++sweep) {
        prepare_panel(sweep != 0);
        for (unsigned i = 0; i < count; ++i) run_rate(i);
        ++bringup_display_hardware_spi.completed_sweeps;
    }
    bringup_display_hardware_spi.current_stage = 7;
    display_hw_save_snapshot();
    for (;;) bringup_stage(7);
}
