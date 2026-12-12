#ifndef STAGE15_GPIO_H
#define STAGE15_GPIO_H
#include <stdint.h>
#include <stdbool.h>
void input_gpio_init(void);
uint16_t input_gpio_sample(void);
void rgb_gpio_init(bool active_low);
void rgb_gpio_write(uint8_t high);
#endif
