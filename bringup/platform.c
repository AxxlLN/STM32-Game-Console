#include "platform.h"
#include "early_registers.h"
#include <stddef.h>

_Static_assert(PWR_BASE + offsetof(PWR_TypeDef, CR3) == EARLY_PWR_CR3, "PWR CR3 address");
_Static_assert(PWR_BASE + offsetof(PWR_TypeDef, CSR1) == EARLY_PWR_CSR1, "PWR CSR1 address");
_Static_assert(PWR_CSR1_ACTVOSRDY == EARLY_PWR_ACTVOSRDY, "ACTVOSRDY mask");
_Static_assert((PWR_CR3_SCUEN | PWR_CR3_LDOEN | PWR_CR3_BYPASS) == EARLY_SUPPLY_MASK &&
               PWR_CR3_SCUEN == EARLY_SCUEN && PWR_CR3_LDOEN == EARLY_LDOEN, "LDO supply bits");
_Static_assert(RCC_BASE + offsetof(RCC_TypeDef, CIFR) == EARLY_RCC_CIFR &&
               RCC_BASE + offsetof(RCC_TypeDef, CICR) == EARLY_RCC_CICR &&
               RCC_CIFR_HSECSSF == EARLY_RCC_HSECSS &&
               RCC_CICR_HSECSSC == EARLY_RCC_HSECSS, "HSE CSS registers");
_Static_assert(DBGMCU_BASE + offsetof(DBGMCU_TypeDef, IDCODE) == EARLY_DBGMCU_IDCODE, "IDCODE address");
_Static_assert(SCB_BASE + offsetof(SCB_Type, VTOR) == EARLY_VTOR, "VTOR address");
_Static_assert(SCB_BASE + offsetof(SCB_Type, CFSR) == EARLY_CFSR, "fault register address");

volatile uint32_t bringup_stage_code, bringup_detail, bringup_core_hz;
volatile uint32_t bringup_reset_flags, bringup_device_id;
static volatile uint32_t data_probe = 0x7150dadaU;
static volatile uint32_t bss_probe;
static uint32_t ticks;

static _Noreturn void startup_stop(uint32_t code)
{
    bringup_stage_code = code;
    for (;;) __NOP();
}

void bringup_platform_init(void)
{
    if (data_probe != 0x7150dadaU) startup_stop(BRINGUP_BAD_DATA);
    if (bss_probe != 0) startup_stop(BRINGUP_BAD_BSS);
    bringup_reset_flags = RCC->RSR;
    bringup_device_id = DBGMCU->IDCODE;
    uint32_t hsi_flags = RCC_CR_HSIRDY | RCC_CR_HSIDIV | RCC_CR_HSEON |
                         RCC_CR_PLL1ON | RCC_CR_PLL2ON | RCC_CR_PLL3ON;
    if ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_HSI ||
        (RCC->CR & hsi_flags) != RCC_CR_HSIRDY ||
        (RCC->D1CFGR & (RCC_D1CFGR_D1CPRE | RCC_D1CFGR_HPRE)) != 0U) {
        startup_stop(BRINGUP_BAD_HSI);
    }
    bringup_tick_start(HSI_HZ);
}

void bringup_tick_start(uint32_t core_hz)
{
    SysTick->CTRL = 0;
    SysTick->LOAD = core_hz / 1000U - 1U;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
    bringup_core_hz = core_hz;
}

uint32_t bringup_millis(void)
{
    if (SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) ++ticks;
    return ticks;
}

void bringup_delay(uint32_t ms)
{
    uint32_t start = bringup_millis();
    while (bringup_millis() - start < ms) {}
}

bool bringup_wait(volatile const uint32_t *reg, uint32_t mask, uint32_t value, uint32_t ms)
{
    uint32_t start = bringup_millis();
    while ((*reg & mask) != value) {
        if (bringup_millis() - start >= ms) return false;
    }
    return true;
}

void bringup_gpio_mode(GPIO_TypeDef *port, unsigned pin, uint32_t mode, uint32_t pull)
{
    unsigned shift = pin * 2U;
    MODIFY_REG(port->PUPDR, 3U << shift, pull << shift);
    MODIFY_REG(port->MODER, 3U << shift, mode << shift);
}

void bringup_led_init(void)
{
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOEEN;
    (void)RCC->AHB4ENR;
    bringup_led_set(false);
    GPIOE->OTYPER &= ~(1U << 3);
    bringup_gpio_mode(GPIOE, 3, 1, 0);
}

void bringup_led_set(bool on)
{
    GPIOE->BSRR = 1U << (on ? 3 : 19);
}

static void pulses(unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        bringup_led_set(true);
        bringup_delay(100);
        bringup_led_set(false);
        bringup_delay(150);
    }
    bringup_delay(650);
}

void bringup_stage(unsigned count)
{
    bringup_stage_code = count;
    pulses(count);
}

_Noreturn void bringup_fail(unsigned stage, uint32_t detail)
{
    bringup_detail = detail;
    bringup_stage_code = 0xf0U + stage;
    for (;;) pulses(stage);
}
