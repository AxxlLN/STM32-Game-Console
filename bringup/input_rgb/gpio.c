#include "gpio.h"
#include "../../input/include/input.h"
#include "../platform.h"

void input_gpio_init(void)
{
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOCEN | RCC_AHB4ENR_GPIOBEN;
    (void)RCC->AHB4ENR;
    MODIFY_REG(GPIOC->PUPDR,0xffffU,0x5555U);
    GPIOC->MODER &= ~0xffffU;
    MODIFY_REG(GPIOB->PUPDR,15U<<20,5U<<20);
    GPIOB->MODER &= ~(15U<<20);
    /* LQFP100 exposes PC2_C/PC3_C. Connect both pads to the GPIO path. */
    RCC->APB4ENR |= RCC_APB4ENR_SYSCFGEN;
    (void)RCC->APB4ENR;
    SYSCFG->PMCR &= ~(SYSCFG_PMCR_PC2SO | SYSCFG_PMCR_PC3SO);
    (void)SYSCFG->PMCR;
}

uint16_t input_gpio_sample(void)
{
    uint16_t c=GPIOC->IDR, b=GPIOB->IDR;
    return input_active_low(c,b);
}

void rgb_gpio_write(uint8_t high)
{
    GPIOE->BSRR = ((uint32_t)(high & 7U) << 7) | ((uint32_t)((~high) & 7U) << 23);
}

void rgb_gpio_init(bool active_low)
{
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOEEN;
    (void)RCC->AHB4ENR;
    rgb_gpio_write(active_low ? 7U : 0U);
    GPIOE->OTYPER &= ~(7U<<7);
    GPIOE->PUPDR &= ~(63U<<14);
    GPIOE->OSPEEDR &= ~(63U<<14);
    MODIFY_REG(GPIOE->MODER,63U<<14,21U<<14);
}
