#ifndef BRINGUP_PLATFORM_H
#define BRINGUP_PLATFORM_H

#include "stm32h7xx.h"
#include <stdbool.h>

#define HSI_HZ 64000000U

enum {
    BRINGUP_BAD_HSI = 0xe3,
    BRINGUP_BAD_DATA = 0xe4,
    BRINGUP_BAD_BSS = 0xe5,
};

extern volatile uint32_t bringup_stage_code, bringup_detail, bringup_core_hz;
extern volatile uint32_t bringup_reset_flags, bringup_device_id;

void bringup_main(void);
void bringup_platform_init(void);
void bringup_tick_start(uint32_t core_hz);
uint32_t bringup_millis(void);
void bringup_delay(uint32_t ms);
bool bringup_wait(volatile const uint32_t *reg, uint32_t mask, uint32_t value, uint32_t ms);
void bringup_led_init(void);
void bringup_led_set(bool on);
void bringup_stage(unsigned count);
_Noreturn void bringup_fail(unsigned stage, uint32_t detail);
void bringup_gpio_mode(GPIO_TypeDef *port, unsigned pin, uint32_t mode, uint32_t pull);

#endif
