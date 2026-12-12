#include "st7789/display.h"
#include "platform.h"

#define TICK_CYCLES (HSI_HZ / 1000U)
#define HALF_SCK_CYCLES (HSI_HZ / 200000U)

const uint32_t lcd_transport = 2U;

static inline void wait_half_period(void)
{
    uint32_t start = SysTick->VAL;
    for (;;) {
        uint32_t now = SysTick->VAL;
        uint32_t elapsed = start >= now ? start - now : start + TICK_CYCLES - now;
        if (elapsed >= HALF_SCK_CYCLES) return;
    }
}

static inline void spi_write_bit(bool high)
{
    GPIOA->BSRR = high ? LCD_MOSI : LCD_MOSI << 16;
    wait_half_period();
    GPIOA->BSRR = LCD_SCK;
    wait_half_period();
    GPIOA->BSRR = LCD_SCK << 16;
}

static void spi_write_byte(uint8_t value)
{
    for (unsigned bit = 0x80U; bit; bit >>= 1U) spi_write_bit((value & bit) != 0);
}

void lcd_bus_init(void)
{
    if (SysTick->LOAD + 1U != TICK_CYCLES ||
        (SysTick->CTRL & (SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk)) !=
        (SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk))
        lcd_fail(LCD_BAD_BITBANG_CLOCK);

    GPIOA->BSRR = (LCD_SCK | LCD_MOSI) << 16;
    GPIOA->OTYPER &= ~(LCD_SCK | LCD_MOSI);
    MODIFY_REG(GPIOA->OSPEEDR, (3U << 10) | (3U << 14), (1U << 10) | (1U << 14));
    bringup_gpio_mode(GPIOA, 5, 1, 0);
    bringup_gpio_mode(GPIOA, 7, 1, 0);
}

unsigned lcd_bus_write(const uint8_t *bytes, uint16_t count)
{
    for (unsigned i = 0; i < count; ++i) {
        spi_write_byte(bytes[i]);
        (void)bringup_millis(); /* Consume COUNTFLAG during slow pixel streams. */
    }
    return 0;
}
