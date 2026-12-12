#include "platform.h"

#define TEST_CORE_HZ 200000000U
#define CLOCK_TIMEOUT 250U

static void setup_vos(void)
{
    MODIFY_REG(PWR->D3CR, PWR_D3CR_VOS, PWR_D3CR_VOS);
    uint32_t ready = PWR_D3CR_VOS | PWR_D3CR_VOSRDY;
    uint32_t active = PWR_CSR1_ACTVOS | PWR_CSR1_ACTVOSRDY;
    if (!bringup_wait(&PWR->D3CR, ready, ready, CLOCK_TIMEOUT) ||
        !bringup_wait(&PWR->CSR1, active, active, CLOCK_TIMEOUT)) {
        bringup_fail(2, PWR->D3CR);
    }
    bringup_stage(2);
}

static void setup_pll(void)
{
    RCC->CR &= ~RCC_CR_HSEBYP;
    RCC->CR |= RCC_CR_HSEON;
    if (!bringup_wait(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY, CLOCK_TIMEOUT)) {
        bringup_fail(3, RCC->CR);
    }
    bringup_stage(3);

    if (RCC->CR & (RCC_CR_PLL1ON | RCC_CR_PLL2ON | RCC_CR_PLL3ON | RCC_CR_PLL1RDY)) {
        bringup_fail(4, RCC->CR);
    }
    /* 25 MHz / 5 = 5 MHz. Wide VCO at 400 MHz, PLL1P = 200 MHz. */
    MODIFY_REG(RCC->PLLCKSELR, RCC_PLLCKSELR_PLLSRC | RCC_PLLCKSELR_DIVM1,
               RCC_PLLCKSELR_PLLSRC_HSE | (5U << RCC_PLLCKSELR_DIVM1_Pos));
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLL1RGE | RCC_PLLCFGR_PLL1VCOSEL |
               RCC_PLLCFGR_PLL1FRACEN | RCC_PLLCFGR_DIVP1EN | RCC_PLLCFGR_DIVQ1EN | RCC_PLLCFGR_DIVR1EN,
               RCC_PLLCFGR_PLL1RGE_2 | RCC_PLLCFGR_DIVP1EN);
    RCC->PLL1DIVR = (79U << RCC_PLL1DIVR_N1_Pos) | (1U << RCC_PLL1DIVR_P1_Pos) |
                   (3U << RCC_PLL1DIVR_Q1_Pos) | (1U << RCC_PLL1DIVR_R1_Pos);
    RCC->CR |= RCC_CR_PLL1ON;
    if (!bringup_wait(&RCC->CR, RCC_CR_PLL1RDY, RCC_CR_PLL1RDY, CLOCK_TIMEOUT)) {
        bringup_fail(4, RCC->CR);
    }
    bringup_stage(4);
}

static void select_pll(void)
{
    MODIFY_REG(RCC->D1CFGR, RCC_D1CFGR_HPRE | RCC_D1CFGR_D1PPRE,
               RCC_D1CFGR_HPRE_DIV2 | RCC_D1CFGR_D1PPRE_DIV2);
    MODIFY_REG(RCC->D2CFGR, RCC_D2CFGR_D2PPRE1 | RCC_D2CFGR_D2PPRE2,
               RCC_D2CFGR_D2PPRE1_DIV2 | RCC_D2CFGR_D2PPRE2_DIV2);
    MODIFY_REG(RCC->D3CFGR, RCC_D3CFGR_D3PPRE, RCC_D3CFGR_D3PPRE_DIV2);
    uint32_t acr = FLASH_ACR_LATENCY_1WS | FLASH_ACR_WRHIGHFREQ_0;
    uint32_t mask = FLASH_ACR_LATENCY | FLASH_ACR_WRHIGHFREQ;
    MODIFY_REG(FLASH->ACR, mask, acr);
    if (!bringup_wait(&FLASH->ACR, mask, acr, 10)) bringup_fail(5, FLASH->ACR);
    __DSB();
    __ISB();

    MODIFY_REG(RCC->CFGR, RCC_CFGR_SW, RCC_CFGR_SW_PLL1);
    if (!bringup_wait(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL1, CLOCK_TIMEOUT)) {
        uint32_t failed_cfgr = RCC->CFGR;
        MODIFY_REG(RCC->CFGR, RCC_CFGR_SW, RCC_CFGR_SW_HSI);
        if (!bringup_wait(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_HSI, CLOCK_TIMEOUT)) {
            bringup_detail = failed_cfgr;
            bringup_stage_code = 0xf7U;
            for (;;) __NOP();
        }
        bringup_fail(6, failed_cfgr);
    }

    bringup_tick_start(TEST_CORE_HZ);
    /* If HSE stops after the switch, hardware can fall back to HSI and signal an NMI. */
    RCC->CR |= RCC_CR_CSSHSEON;
    bringup_stage(5);
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    bringup_stage(1);
    setup_vos();
    setup_pll();
    select_pll();
    for (;;) {
        bringup_led_set(true);
        bringup_delay(150);
        bringup_led_set(false);
        bringup_delay(850);
    }
}
