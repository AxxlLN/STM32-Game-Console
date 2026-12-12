#include "platform.h"
#include "st7789/display.h"

static void stage(unsigned number)
{
    bringup_lcd.stage = number;
    bringup_stage(number);
}

void lcd_reset_pin(bool high)
{
    GPIOB->BSRR = high ? LCD_RESET : LCD_RESET << 16;
}

void lcd_dc_pin(bool data)
{
    GPIOB->BSRR = data ? LCD_DC : LCD_DC << 16;
}

_Noreturn void lcd_fail(unsigned code)
{
    bringup_lcd.error = code;
    bringup_detail = code;
    bringup_stage_code = 0xf0U | bringup_lcd.stage;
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

static void register_byte(uint8_t cmd, uint8_t value)
{
    lcd_write_command(cmd);
    lcd_write_data(&value, 1);
}

static void ili9341_init(void)
{
    /* ILITEK ILI9341 §8.2, §12, §15.4. Keep factory panel power and VCOM. */
    lcd_write_command(0x01); /* SWRESET loads defaults. */
    bringup_delay(150);
    lcd_write_command(0x11); /* SLPOUT starts power conversion and panel scanning. */
    bringup_delay(150);
    register_byte(0x3a, 0x55); /* RGB565 on the MCU interface. */
    register_byte(0x36, 0x08); /* Portrait 240x320, BGR panel order. */
    register_byte(0x26, 0x01); /* ILITEK gamma curve 1 (2.2). */
    lcd_write_command(0x38); /* IDMOFF: full color. */
    lcd_write_command(0x34); /* TEOFF: unused TE output. */
    lcd_write_command(0x13); /* NORON: full-screen scan. */
    lcd_set_inversion(false);
    lcd_write_command(0x29); /* DISPON. */
    bringup_delay(30);
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    bringup_lcd.signature = 0x494c4931U; /* ILI1, same remaining layout as 04/05. */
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
    ili9341_init();
    stage(4);
    stage(5);

    for (;;) {
        for (enum LcdPattern p = LCD_RED; p <= LCD_CHECKERBOARD; ++p) {
            lcd_draw_pattern(p); /* CASET, PASET, RAMWR and RGB565 are shared. */
            bringup_led_set(true);
            bringup_delay(100);
            bringup_led_set(false);
            bringup_delay(1900);
        }
        lcd_set_inversion(!bringup_lcd.inversion);
    }
}
