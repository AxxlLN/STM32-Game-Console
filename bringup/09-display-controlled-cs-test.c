#include "display_cs/spi.h"
#include "platform.h"
#include "st7789/display.h"
#include <stddef.h>

#define LCD_SDO (1U << 6)
#define LCD_CS (1U << 15)
#define TICK_CYCLES (HSI_HZ / 1000U)
#define HALF_SCK_CYCLES (HSI_HZ / 200000U)

enum { CS_HELD_LOW = 0x40, CS_BAD_TICK, CS_BAD_SAMPLE_COUNT, CS_BAD_WRITE };

typedef struct {
    uint32_t magic, version, current_stage, completed_cycles, error, controller;
    uint32_t completed_samples, total_samples, transactions, tx_bytes, full_frames;
    uint32_t gpioa_moder, gpioa_odr, gpioa_idr, gpiob_moder, gpiob_odr, gpiob_idr;
    uint32_t signature_mask, readback_mask, profile_mask, pattern;
    DisplayCsSample samples[DISPLAY_SAMPLES];
} DisplayControlledCs;

_Static_assert(sizeof(DisplayCsSample) == 12U &&
               offsetof(DisplayControlledCs, samples) == 84U &&
               sizeof(DisplayControlledCs) == 2532U, "SWD record layout");
volatile DisplayControlledCs bringup_display_controlled_cs;

static bool graphics_open, graphics_data;

static void gpio_snapshot(void)
{
    bringup_display_controlled_cs.gpioa_moder = GPIOA->MODER;
    bringup_display_controlled_cs.gpioa_odr = GPIOA->ODR;
    bringup_display_controlled_cs.gpioa_idr = GPIOA->IDR;
    bringup_display_controlled_cs.gpiob_moder = GPIOB->MODER;
    bringup_display_controlled_cs.gpiob_odr = GPIOB->ODR;
    bringup_display_controlled_cs.gpiob_idr = GPIOB->IDR;
}

static void stage(unsigned number)
{
    gpio_snapshot();
    bringup_display_controlled_cs.current_stage = number;
    bringup_stage(number);
}

_Noreturn void lcd_fail(unsigned code)
{
    if (graphics_open) cs_end();
    gpio_snapshot();
    bringup_display_controlled_cs.error = code;
    bringup_detail = code;
    bringup_stage_code = 0xf0U | bringup_display_controlled_cs.current_stage;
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

void cs_pin_select(bool selected)
{
    GPIOB->BSRR = selected ? LCD_CS << 16 : LCD_CS;
}

void cs_pin_clock(bool high)
{
    GPIOA->BSRR = high ? LCD_SCK : LCD_SCK << 16;
}

void cs_pin_dc(bool data)
{
    GPIOB->BSRR = data ? LCD_DC : LCD_DC << 16;
}

void cs_pin_sda(bool high)
{
    GPIOA->BSRR = high ? LCD_MOSI : LCD_MOSI << 16;
}

void cs_pin_sda_output(bool output)
{
    MODIFY_REG(GPIOA->MODER, 3U << 14, (uint32_t)output << 14);
    __DSB();
}

uint8_t cs_pin_input(void)
{
    return (GPIOA->IDR & (LCD_SDO | LCD_MOSI)) >> 6;
}

void cs_half_period(void)
{
    uint32_t start = SysTick->VAL;
    for (;;) {
        uint32_t now = SysTick->VAL;
        uint32_t elapsed = start >= now ? start - now : start + TICK_CYCLES - now;
        if (elapsed >= HALF_SCK_CYCLES) return;
    }
}

void cs_transaction_started(void)
{
    ++bringup_display_controlled_cs.transactions;
}

void cs_tx_count(unsigned count)
{
    bringup_display_controlled_cs.tx_bytes += count;
}

void lcd_reset_pin(bool high)
{
    GPIOB->BSRR = high ? LCD_RESET : LCD_RESET << 16;
}

void lcd_dc_pin(bool data)
{
    graphics_data = data;
}

unsigned lcd_bus_write(const uint8_t *bytes, uint16_t count)
{
    if (!count || (graphics_data && !graphics_open)) return CS_BAD_WRITE;
    if (!graphics_data) {
        if (graphics_open) cs_end();
        cs_begin();
        graphics_open = true;
    }
    cs_write(graphics_data, bytes, count);
    return 0;
}

static void gpio_init(void)
{
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOAEN | RCC_AHB4ENR_GPIOBEN;
    (void)RCC->AHB4ENR;
    GPIOB->BSRR = LCD_CS | ((LCD_RESET | LCD_DC) << 16);
    GPIOA->BSRR = (LCD_SCK | LCD_MOSI) << 16;
    /* Do not drive a CS-GND strap. A connected CS must rise with the weak pull-up first. */
    bringup_gpio_mode(GPIOB, 15, 0, 1);
    bringup_delay(2);
    if (!(GPIOB->IDR & LCD_CS)) lcd_fail(CS_HELD_LOW);
    GPIOA->OTYPER &= ~(LCD_SCK | LCD_MOSI);
    GPIOB->OTYPER &= ~(LCD_RESET | LCD_DC | LCD_CS);
    MODIFY_REG(GPIOA->OSPEEDR, (3U << 10) | (3U << 14), (1U << 10) | (1U << 14));
    bringup_gpio_mode(GPIOB, 15, 1, 1);
    GPIOB->PUPDR &= ~(3U << 30);
    bringup_gpio_mode(GPIOB, 0, 1, 0);
    bringup_gpio_mode(GPIOB, 1, 1, 0);
    bringup_gpio_mode(GPIOA, 5, 1, 0);
    bringup_gpio_mode(GPIOA, 6, 0, 0);
    bringup_gpio_mode(GPIOA, 7, 1, 0);
}

static void param(uint8_t cmd, uint8_t value)
{
    cs_write_register(cmd, &value, 1);
}

static void command(uint8_t cmd)
{
    cs_write_register(cmd, NULL, 0);
}

static void leave_sleep(void)
{
    command(0x11);
    bringup_delay(150);
}

static void capture_family(enum DisplayController family, unsigned count)
{
    bringup_display_controlled_cs.controller = family;
    lcd_hardware_reset();
    for (unsigned phase = 0; phase < DISPLAY_PHASES; ++phase) {
        if (phase == 1) {
            leave_sleep();
            param(0x3a, 0x55);
            param(0x36, 0x08); /* Set BGR for readback, distinct from the reset value. */
        }
        for (unsigned pull = 0; pull < DISPLAY_PULLS; ++pull) {
            bringup_gpio_mode(GPIOA, 6, 0, pull);
            bringup_gpio_mode(GPIOA, 7, 0, pull);
            bringup_delay(1);
            for (unsigned repeat = 0; repeat < DISPLAY_REPEATS; ++repeat) {
                for (unsigned i = 0; i < count; ++i) {
                    unsigned index = bringup_display_controlled_cs.completed_samples;
                    if (index >= DISPLAY_SAMPLES) lcd_fail(CS_BAD_SAMPLE_COUNT);
                    cs_read_register(&cs_read_commands[i], family == DISPLAY_ST7789V,
                                     &bringup_display_controlled_cs.samples[index]);
                    __DMB();
                    bringup_display_controlled_cs.completed_samples = index + 1;
                }
            }
        }
    }
    bringup_gpio_mode(GPIOA, 6, 0, 0);
    bringup_gpio_mode(GPIOA, 7, 0, 0);
}

static const volatile uint8_t *reply(unsigned index, bool sda)
{
    const volatile DisplayCsSample *sample = &bringup_display_controlled_cs.samples[index];
    return sda ? sample->sda : sample->sdo;
}

static void evaluate_family(enum DisplayController family, unsigned offset, unsigned count)
{
    for (unsigned line = 0; line < 2; ++line) {
        bool id_matches = true, registers_changed = true;
        for (unsigned trial = 0; trial < DISPLAY_REPEATS * DISPLAY_PULLS; ++trial) {
            unsigned before = offset + trial * count;
            unsigned after = before + DISPLAY_REPEATS * DISPLAY_PULLS * count;
            for (unsigned phase = 0; phase < DISPLAY_PHASES; ++phase) {
                unsigned i = phase ? after : before;
                if (family == DISPLAY_ST7789V) {
                    const volatile uint8_t *id = reply(i, line);
                    id_matches &= id[0] == 0x85U && id[1] == 0x85U && id[2] == 0x52U &&
                                  reply(i + 5, line)[0] == id[0] &&
                                  reply(i + 6, line)[0] == id[1] &&
                                  reply(i + 7, line)[0] == id[2];
                } else {
                    const volatile uint8_t *id = reply(i + 8, line);
                    id_matches &= id[0] == 0x00U && id[1] == 0x93U && id[2] == 0x41U;
                }
            }
            registers_changed &= (reply(before + 2, line)[0] & 0x10U) == 0 &&
                                 (reply(after + 2, line)[0] & 0x10U) == 0x10U &&
                                 (reply(before + 3, line)[0] & 0xfcU) == 0 &&
                                 (reply(after + 3, line)[0] & 0xfcU) == 0x08U &&
                                 (reply(before + 4, line)[0] & 7U) == 6U &&
                                 (reply(after + 4, line)[0] & 7U) == 5U;
        }
        unsigned bit = 1U << (2U * (family - 1U) + line);
        if (id_matches) bringup_display_controlled_cs.signature_mask |= bit;
        if (registers_changed) bringup_display_controlled_cs.readback_mask |= bit;
    }
}

static void init_st7789v(bool identified)
{
    if (identified) {
        /* Sitronix reset values for scan configuration. Keep panel-specific
           gate voltages, VCOM, VRH, VDV, power and gamma table from reset. */
        const uint8_t porch[] = {0x08, 0x08, 0x00, 0x22, 0x22};
        cs_write_register(0xb2, porch, sizeof(porch));
        param(0xc0, 0x2c);
        param(0xc6, 0x0f);
    }
    param(0x36, 0x00);
}

static void init_ili9341(bool identified)
{
    if (identified) {
        /* ILITEK reset values for normal frame timing. Keep factory
           power, VCOM and E0/E1, which depend on the glass. */
        const uint8_t frequency[] = {0x00, 0x1b};
        cs_write_register(0xb1, frequency, sizeof(frequency));
    }
    param(0x36, 0x08);
}

static void render_family(enum DisplayController family, unsigned number, bool inverted)
{
    bringup_display_controlled_cs.controller = family;
    stage(number);
    lcd_hardware_reset();
    command(0x01);
    bringup_delay(150);
    leave_sleep();

    /* Shared opcodes may have different meanings in the extended banks.
       Use family-specific writes only after an unambiguous ID and DCS readback. */
    unsigned matched = bringup_display_controlled_cs.signature_mask &
                       bringup_display_controlled_cs.readback_mask;
    unsigned family_bits = family == DISPLAY_ST7789V ? 3U : 12U;
    bool identified = (matched & family_bits) && !(matched & ~family_bits);
    if (identified) bringup_display_controlled_cs.profile_mask |= 1U << (family - 1U);
    if (family == DISPLAY_ST7789V) init_st7789v(identified);
    else init_ili9341(identified);
    param(0x3a, 0x55);
    param(0x26, 0x01);
    command(0x38);
    command(0x34);
    command(0x13);
    command(inverted ? 0x21 : 0x20);
    command(0x29);
    bringup_delay(30);

    for (enum LcdPattern pattern = LCD_RED; pattern <= LCD_CHECKERBOARD; ++pattern) {
        bringup_display_controlled_cs.pattern = pattern;
        lcd_draw_pattern(pattern);
        cs_end();
        graphics_open = false;
        ++bringup_display_controlled_cs.full_frames;
        gpio_snapshot();
        bringup_delay(2000);
    }
    bringup_display_controlled_cs.pattern = 0;
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    bringup_display_controlled_cs.magic = 0x4c435339U; /* LCS9 */
    bringup_display_controlled_cs.version = 1;
    bringup_display_controlled_cs.total_samples = DISPLAY_SAMPLES;
    bringup_display_controlled_cs.current_stage = 1;
    bringup_stage(1);
    if (SysTick->LOAD + 1U != TICK_CYCLES ||
        (SysTick->CTRL & (SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk)) !=
        (SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk))
        lcd_fail(CS_BAD_TICK);
    gpio_init();
    stage(2);

    for (;;) {
        bringup_display_controlled_cs.current_stage = 2;
        bringup_display_controlled_cs.completed_samples = 0;
        bringup_display_controlled_cs.signature_mask = 0;
        bringup_display_controlled_cs.readback_mask = 0;
        bringup_display_controlled_cs.profile_mask = 0;
        capture_family(DISPLAY_ST7789V, DISPLAY_ST_COMMANDS);
        capture_family(DISPLAY_ILI9341, DISPLAY_ILI_COMMANDS);
        if (bringup_display_controlled_cs.completed_samples != DISPLAY_SAMPLES)
            lcd_fail(CS_BAD_SAMPLE_COUNT);
        evaluate_family(DISPLAY_ST7789V, 0, DISPLAY_ST_COMMANDS);
        evaluate_family(DISPLAY_ILI9341, DISPLAY_PHASES * DISPLAY_PULLS * DISPLAY_REPEATS * DISPLAY_ST_COMMANDS,
                        DISPLAY_ILI_COMMANDS);
        bringup_display_controlled_cs.controller = DISPLAY_NONE;
        stage(3);
        bool inverted = (bringup_display_controlled_cs.completed_cycles & 1U) != 0;
        render_family(DISPLAY_ST7789V, 4, inverted);
        render_family(DISPLAY_ILI9341, 5, inverted);
        bringup_display_controlled_cs.controller = DISPLAY_NONE;
        ++bringup_display_controlled_cs.completed_cycles;
        stage(6);
    }
}
