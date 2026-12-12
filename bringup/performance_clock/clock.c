#include "performance.h"
#ifdef DISPLAY_HIGHSPEED
#include "../display_highspeed/highspeed.h"
#endif
#include "../display_dma/diagnostics.h"
#include "../platform.h"

#define HSE_CLOCK 25000000U
#define PLL_DIV(n, p, q) (((n) - 1U) | (((p) - 1U) << RCC_PLL1DIVR_P1_Pos) | \
                      (((q) - 1U) << RCC_PLL1DIVR_Q1_Pos) | (1U << RCC_PLL1DIVR_R1_Pos))

static bool check(const volatile uint32_t *reg, uint32_t mask, uint32_t value, unsigned timeout)
{
    if (performance_wait(reg, mask, value, timeout)) return true;
    performance_fail(PERF_CLOCK_REGISTER, reg, mask, value, *reg);
    return false;
}

static void select_bits(volatile uint32_t *reg, uint32_t mask, uint32_t value)
{
    MODIFY_REG(*reg, mask, value);
    (void)*reg;
}

uint32_t board_dma_clock_init(void)
{
    const uint32_t core = PERFORMANCE_CPU_MHZ * 1000000U;
    const bool boost = PERFORMANCE_CPU_MHZ == 480;
    /* SPI123SEL resets to PLL1Q. Keep that source alive for the first
       glitchless switch; the SPI sweep itself uses only PLL2P and PLL3P. */
    const uint32_t div1 = PLL_DIV(PERFORMANCE_CPU_MHZ * 2U / 5U, 2U, 8U);
    const uint32_t div2 = PLL_DIV(128U, 10U, 2U); /* 640 MHz VCO, 64 MHz P */
#ifdef DISPLAY_HIGHSPEED
    const HighClock spi = high_clock(HIGH_SCK_HZ);
    const uint32_t div3 = spi.mux == 2 ? PLL_DIV(spi.n, spi.p, 2U) : PLL_DIV(80U, 4U, 2U);
#else
    const uint32_t div3 = PLL_DIV(80U, 4U, 2U);   /* 400 MHz VCO, 100 MHz P */
#endif
    const uint32_t clocks_on = RCC_CR_PLL1ON | RCC_CR_PLL2ON | RCC_CR_PLL3ON;
    const uint32_t clocks_ready = RCC_CR_PLL1RDY | RCC_CR_PLL2RDY | RCC_CR_PLL3RDY;
    const uint32_t vos = PWR_D3CR_VOS | PWR_D3CR_VOSRDY;
    const uint32_t acr_mask = FLASH_ACR_LATENCY | FLASH_ACR_WRHIGHFREQ;
    const uint32_t acr = boost ? FLASH_ACR_LATENCY_4WS | FLASH_ACR_WRHIGHFREQ_1 :
                         core == 400000000U ? FLASH_ACR_LATENCY_2WS | FLASH_ACR_WRHIGHFREQ_1 :
                                            FLASH_ACR_LATENCY_1WS | FLASH_ACR_WRHIGHFREQ_0;
    const uint32_t d1 = RCC_D1CFGR_HPRE_DIV2 | RCC_D1CFGR_D1PPRE_DIV2;
    const uint32_t d2 = RCC_D2CFGR_D2PPRE1_DIV2 | RCC_D2CFGR_D2PPRE2_DIV2;
    const uint32_t d3 = RCC_D3CFGR_D3PPRE_DIV2;

    dma_early_enter(EARLY_CLOCK);
    performance_enter(PERF_HSI);
    if (!check(&RCC->CR, RCC_CR_HSIRDY | RCC_CR_HSIDIV | clocks_on | clocks_ready,
               RCC_CR_HSIRDY, 10) ||
        !check(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_HSI, 10)) return 0;

    performance_enter(PERF_VOLTAGE);
    RCC->APB4ENR |= RCC_APB4ENR_SYSCFGEN;
    (void)RCC->APB4ENR;
    if (!check(&SYSCFG->PWRCR, SYSCFG_PWRCR_ODEN, 0, 1)) return 0;
    select_bits(&PWR->D3CR, PWR_D3CR_VOS, PWR_D3CR_VOS); /* VOS1 */
    if (!check(&PWR->D3CR, vos, vos, 250) ||
        !check(&PWR->CSR1, PWR_CSR1_ACTVOS | PWR_CSR1_ACTVOSRDY,
               PWR_CSR1_ACTVOS | PWR_CSR1_ACTVOSRDY, 250)) return 0;
    if (boost) {
        SYSCFG->PWRCR |= SYSCFG_PWRCR_ODEN;
        (void)SYSCFG->PWRCR;
        if (!check(&SYSCFG->PWRCR, SYSCFG_PWRCR_ODEN, SYSCFG_PWRCR_ODEN, 1) ||
            !check(&PWR->D3CR, vos, vos, 250) ||
            !check(&PWR->CSR1, PWR_CSR1_ACTVOSRDY, PWR_CSR1_ACTVOSRDY, 250)) return 0;
    }

    performance_enter(PERF_FLASH);
    select_bits(&FLASH->ACR, acr_mask, acr);
    if (!check(&FLASH->ACR, acr_mask, acr, 10)) return 0;
    __DSB();
    __ISB();

    performance_enter(PERF_HSE);
    select_bits(&RCC->CR, RCC_CR_HSEBYP | RCC_CR_HSEON, RCC_CR_HSEON);
    if (!check(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY, 250)) return 0;

    performance_enter(PERF_PLL_CONFIG);
    const uint32_t input = RCC_PLLCKSELR_PLLSRC_HSE | (5U << RCC_PLLCKSELR_DIVM1_Pos) |
                           (5U << RCC_PLLCKSELR_DIVM2_Pos) | (5U << RCC_PLLCKSELR_DIVM3_Pos);
    const uint32_t pll = RCC_PLLCFGR_PLL1RGE_2 | RCC_PLLCFGR_PLL2RGE_2 | RCC_PLLCFGR_PLL3RGE_2 |
                         RCC_PLLCFGR_DIVP1EN | RCC_PLLCFGR_DIVQ1EN |
                         RCC_PLLCFGR_DIVP2EN | RCC_PLLCFGR_DIVP3EN;
    RCC->PLLCKSELR = input;
    RCC->PLLCFGR = pll; /* 4–8 MHz range, wide VCO, integer PLLs */
    RCC->PLL1DIVR = div1;
    RCC->PLL2DIVR = div2;
    RCC->PLL3DIVR = div3;
    if (!check(&RCC->PLLCKSELR, UINT32_MAX, input, 1) ||
        !check(&RCC->PLLCFGR, UINT32_MAX, pll, 1) ||
        !check(&RCC->PLL1DIVR, UINT32_MAX, div1, 1) ||
        !check(&RCC->PLL2DIVR, UINT32_MAX, div2, 1) ||
        !check(&RCC->PLL3DIVR, UINT32_MAX, div3, 1)) return 0;

    performance_enter(PERF_PLL_LOCK);
    dma_early_enter(EARLY_PLL_READY);
    RCC->CR |= clocks_on;
    if (!check(&RCC->CR, clocks_ready, clocks_ready, 25)) return 0;

    performance_enter(PERF_BUSES);
    RCC->D1CFGR = d1;
    RCC->D2CFGR = d2;
    RCC->D3CFGR = d3;
    RCC->CFGR &= ~RCC_CFGR_TIMPRE;
    if (!check(&RCC->D1CFGR, UINT32_MAX, d1, 1) ||
        !check(&RCC->D2CFGR, UINT32_MAX, d2, 1) ||
        !check(&RCC->D3CFGR, UINT32_MAX, d3, 1) ||
        !check(&RCC->CFGR, RCC_CFGR_TIMPRE, 0, 1)) return 0;

    performance_enter(PERF_SYSCLK);
    select_bits(&RCC->CFGR, RCC_CFGR_SW, RCC_CFGR_SW_PLL1);
    if (!check(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL1, 25)) return 0;
    __DSB();
    __ISB();
    bringup_tick_start(core);
    RCC->CR |= RCC_CR_CSSHSEON;

    performance_enter(PERF_CLOCK_CHECK);
    if (!check(&RCC->CR, clocks_ready | RCC_CR_HSERDY, clocks_ready | RCC_CR_HSERDY, 1) ||
        !check(&FLASH->ACR, acr_mask, acr, 1) ||
        !check(&PWR->D3CR, vos, vos, 1) ||
        !check(&PWR->CSR1, PWR_CSR1_ACTVOSRDY, PWR_CSR1_ACTVOSRDY, 1)) return 0;

    volatile PerformanceRecord *d = &bringup_performance_clock;
    uint32_t vco_in = HSE_CLOCK / ((RCC->PLLCKSELR & RCC_PLLCKSELR_DIVM1) >> RCC_PLLCKSELR_DIVM1_Pos);
    uint32_t vco = vco_in * ((RCC->PLL1DIVR & RCC_PLL1DIVR_N1) + 1U);
    d->sysclk_hz = vco / (((RCC->PLL1DIVR & RCC_PLL1DIVR_P1) >> RCC_PLL1DIVR_P1_Pos) + 1U);
    d->cpu_hz = d->sysclk_hz; /* Verified D1CPRE=/1, HPRE=/2, PPRE=/2. */
    d->hclk_hz = d->cpu_hz / 2U;
    for (unsigned i = 0; i < 4; ++i) d->apb_hz[i] = d->hclk_hz / 2U;
    d->timer_hz[0] = d->timer_hz[1] = d->hclk_hz;
    d->vos = boost ? 0 : 1;
    d->latency = FLASH->ACR & FLASH_ACR_LATENCY;
    d->wrhighfreq = (FLASH->ACR & FLASH_ACR_WRHIGHFREQ) >> FLASH_ACR_WRHIGHFREQ_Pos;
    if (d->cpu_hz != core) {
        performance_fail(PERF_CLOCK_REGISTER, &RCC->PLL1DIVR, UINT32_MAX, core, d->cpu_hz);
        return 0;
    }
    return core;
}
