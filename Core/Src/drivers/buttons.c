#include "drivers/buttons.h"
#include "board.h"

ButtonState buttons;
const char *const button_names[BUTTON_COUNT] = {
    "UP", "DOWN", "LEFT", "RIGHT", "A", "B", "START", "SELECT", "L", "R"
};
const char *const button_pins[BUTTON_COUNT] = {
    "PC0", "PC1", "PC2", "PC3", "PC4", "PC5", "PC6", "PC7", "PB10", "PB11"
};

void buttons_init(void)
{
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    /* LQFP100 exposes PC2_C and PC3_C. Close the pads' switches to the digital GPIO. */
    HAL_SYSCFG_AnalogSwitchConfig(SYSCFG_SWITCH_PC2 | SYSCFG_SWITCH_PC3, SYSCFG_SWITCH_PC2_CLOSE);
    GPIO_InitTypeDef gpio = { .Pin = 0xFFU, .Mode = GPIO_MODE_INPUT, .Pull = GPIO_PULLUP };
    HAL_GPIO_Init(GPIOC, &gpio);
    gpio.Pin = GPIO_PIN_10 | GPIO_PIN_11;
    HAL_GPIO_Init(GPIOB, &gpio);
}

void buttons_update(uint32_t now)
{
    uint32_t port_c = GPIOC->IDR;
    uint32_t port_b = GPIOB->IDR;
    uint16_t pressed = ((~port_c) & 0xFFU) | (((~port_b) >> 2U) & 0x300U);
    buttons_sample(&buttons, pressed, now);
}
