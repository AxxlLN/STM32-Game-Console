#include "display.h"
#include "../platform.h"

static void stage(unsigned number)
{
    bringup_lcd.stage = number;
    bringup_stage(number);
}

_Noreturn void lcd_fail(unsigned code)
{
    bringup_lcd.error = code;
    bringup_detail = code;
    bringup_stage_code = 0xf0U | bringup_lcd.stage;
    for (;;) {
        /* Two long pulses are distinct from all success groups. */
        for (unsigned i = 0; i < 2U; ++i) {
            bringup_led_set(true);
            bringup_delay(800);
            bringup_led_set(false);
            bringup_delay(250);
        }
        bringup_delay(1100);
    }
}

void lcd_reset_pin(bool high)
{
    GPIOB->BSRR = high ? LCD_RESET : LCD_RESET << 16;
}

void lcd_dc_pin(bool data)
{
    GPIOB->BSRR = data ? LCD_DC : LCD_DC << 16;
}

static void render(enum LcdPattern pattern)
{
    lcd_draw_pattern(pattern);
    bringup_led_set(true);
    bringup_delay(100);
    bringup_led_set(false);
    bringup_delay(1900);
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    bringup_lcd.signature = 0x4c434431U; /* LCD1 */
    bringup_lcd.transport = lcd_transport;
    stage(1);

    bringup_lcd.stage = 2;
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOAEN | RCC_AHB4ENR_GPIOBEN;
    (void)RCC->AHB4ENR;
    GPIOB->BSRR = (LCD_RESET | LCD_DC) << 16;
    GPIOB->OTYPER &= ~(LCD_RESET | LCD_DC);
    bringup_gpio_mode(GPIOB, 0, 1, 0);
    bringup_gpio_mode(GPIOB, 1, 1, 0);
    lcd_bus_init();
    stage(2);

    bringup_lcd.stage = 3;
    lcd_hardware_reset();
    stage(3);

    bringup_lcd.stage = 4;
    lcd_init();
    stage(4);
    stage(5);

    if (lcd_transport == 2U) render(LCD_SWATCHES);
    for (;;) {
        for (enum LcdPattern p = LCD_RED; p <= LCD_CHECKERBOARD; ++p) render(p);
        lcd_set_inversion(!bringup_lcd.inversion);
    }
}
