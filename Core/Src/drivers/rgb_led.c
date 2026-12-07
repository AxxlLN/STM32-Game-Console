#include "drivers/rgb_led.h"
#include "board.h"

#define RGB_PINS (GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9)
const char *const rgb_names[RGB_COUNT] = { "RED", "GREEN", "BLUE", "YELLOW", "CYAN", "MAGENTA", "WHITE", "OFF" };

void rgb_init(void)
{
    __HAL_RCC_GPIOE_CLK_ENABLE();
    rgb_set(RGB_OFF);
    GPIO_InitTypeDef gpio = { .Pin = RGB_PINS, .Mode = GPIO_MODE_OUTPUT_PP, .Speed = GPIO_SPEED_FREQ_LOW };
    HAL_GPIO_Init(GPIOE, &gpio);
}

void rgb_set(unsigned color)
{
    static const uint8_t channels[] = { 1, 2, 4, 3, 6, 5, 7, 0 };
    uint32_t high = (uint32_t)(channels[color] ^ (RGB_COMMON_ANODE ? 7U : 0U)) << 7U;
    GPIOE->BSRR = high | ((RGB_PINS & ~high) << 16U);
}

uint8_t rgb_levels(void)
{
    return (uint8_t)((GPIOE->IDR & RGB_PINS) >> 7U);
}
