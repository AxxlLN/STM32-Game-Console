#include "platform.h"

#define LCD_OUTPUTS 3U
#define RGB_OUTPUTS (7U << 7)
volatile uint32_t bringup_button_levels;

void bringup_main(void)
{
    bringup_platform_init();
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOBEN | RCC_AHB4ENR_GPIOCEN | RCC_AHB4ENR_GPIOEEN;
    (void)RCC->AHB4ENR;

    GPIOB->BSRR = LCD_OUTPUTS << 16;
    GPIOE->BSRR = RGB_OUTPUTS << 16;
    GPIOB->OTYPER &= ~LCD_OUTPUTS;
    GPIOE->OTYPER &= ~RGB_OUTPUTS;
    for (unsigned pin = 0; pin < 2U; ++pin) {
        bringup_gpio_mode(GPIOB, pin, 1, 0);
        bringup_gpio_mode(GPIOC, pin, 0, 1);
    }
    for (unsigned pin = 7; pin <= 9; ++pin) {
        bringup_gpio_mode(GPIOE, pin, 1, 0);
    }

    bringup_stage_code = 1U;
    bool high = false;
    uint32_t edge = bringup_millis();
    for (;;) {
        bringup_button_levels = GPIOC->IDR & 3U;
        if (bringup_millis() - edge >= 3000U) {
            edge += 3000U;
            high = !high;
            GPIOB->BSRR = high ? LCD_OUTPUTS : LCD_OUTPUTS << 16;
            GPIOE->BSRR = high ? RGB_OUTPUTS : RGB_OUTPUTS << 16;
        }
    }
}
