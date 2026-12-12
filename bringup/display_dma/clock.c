#include "diagnostics.h"
#include "../platform.h"

#define PLL_WAIT_MS 25U
#define CORE200 200000000U

static bool pll_configure(bool crystal)
{
    if (!dma_expect(&RCC->CR, RCC_CR_PLL1ON | RCC_CR_PLL2ON | RCC_CR_PLL1RDY | RCC_CR_PLL2RDY, 0))
        return false;
    unsigned m1 = crystal ? 5U : 12U, m2 = crystal ? 5U : 10U;
    unsigned n1 = crystal ? 80U : 75U, n2 = crystal ? 128U : 60U;
    unsigned p2 = crystal ? 10U : 6U;
    MODIFY_REG(RCC->PLLCKSELR, RCC_PLLCKSELR_PLLSRC | RCC_PLLCKSELR_DIVM1 |
               RCC_PLLCKSELR_DIVM2, (crystal ? RCC_PLLCKSELR_PLLSRC_HSE : RCC_PLLCKSELR_PLLSRC_HSI) |
               (m1 << RCC_PLLCKSELR_DIVM1_Pos) | (m2 << RCC_PLLCKSELR_DIVM2_Pos));

    /* Both mux inputs run before the first SPI123SEL switch. Wide VCO; inputs 4–8 MHz. */
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLL1RGE | RCC_PLLCFGR_PLL1VCOSEL |
               RCC_PLLCFGR_PLL1FRACEN | RCC_PLLCFGR_DIVP1EN | RCC_PLLCFGR_DIVQ1EN |
               RCC_PLLCFGR_DIVR1EN | RCC_PLLCFGR_PLL2RGE | RCC_PLLCFGR_PLL2VCOSEL |
               RCC_PLLCFGR_PLL2FRACEN | RCC_PLLCFGR_DIVP2EN | RCC_PLLCFGR_DIVQ2EN |
               RCC_PLLCFGR_DIVR2EN,
               RCC_PLLCFGR_PLL1RGE_2 | RCC_PLLCFGR_PLL2RGE_2 |
               RCC_PLLCFGR_DIVQ1EN | RCC_PLLCFGR_DIVP2EN | (crystal ? RCC_PLLCFGR_DIVP1EN : 0U));
    RCC->PLL1DIVR = ((n1 - 1U) << RCC_PLL1DIVR_N1_Pos) | (1U << RCC_PLL1DIVR_P1_Pos) |
                   (3U << RCC_PLL1DIVR_Q1_Pos) | (1U << RCC_PLL1DIVR_R1_Pos);
    RCC->PLL2DIVR = ((n2 - 1U) << RCC_PLL2DIVR_N2_Pos) | ((p2 - 1U) << RCC_PLL2DIVR_P2_Pos) |
                   (1U << RCC_PLL2DIVR_Q2_Pos) | (1U << RCC_PLL2DIVR_R2_Pos);
    RCC->CR |= RCC_CR_PLL1ON | RCC_CR_PLL2ON;
    unsigned ready = RCC_CR_PLL1RDY | RCC_CR_PLL2RDY;
    dma_early_enter(EARLY_PLL_READY);
    return dma_wait_for_reg(&RCC->CR, ready, ready, PLL_WAIT_MS);
}

uint32_t board_dma_clock_init(void)
{
    dma_early_enter(EARLY_CLOCK);
    if (DISPLAY_DMA_CPU200) {
        /* CPU supply and bus profile follow the physically tested 02. */
        MODIFY_REG(PWR->D3CR, PWR_D3CR_VOS, PWR_D3CR_VOS);
        uint32_t vos = PWR_D3CR_VOS | PWR_D3CR_VOSRDY;
        uint32_t active = PWR_CSR1_ACTVOS | PWR_CSR1_ACTVOSRDY;
        if (!dma_wait_for_reg(&PWR->D3CR, vos, vos, 250) ||
            !dma_wait_for_reg(&PWR->CSR1, active, active, 250)) return 0;
        RCC->CR &= ~RCC_CR_HSEBYP;
        RCC->CR |= RCC_CR_HSEON;
        if (!dma_wait_for_reg(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY, 250)) return 0;
        MODIFY_REG(RCC->D1CFGR, RCC_D1CFGR_HPRE | RCC_D1CFGR_D1PPRE,
                   RCC_D1CFGR_HPRE_DIV2 | RCC_D1CFGR_D1PPRE_DIV2);
        MODIFY_REG(RCC->D3CFGR, RCC_D3CFGR_D3PPRE, RCC_D3CFGR_D3PPRE_DIV2);
        unsigned mask = FLASH_ACR_LATENCY | FLASH_ACR_WRHIGHFREQ;
        unsigned acr = FLASH_ACR_LATENCY_1WS | FLASH_ACR_WRHIGHFREQ_0;
        MODIFY_REG(FLASH->ACR, mask, acr);
        if (!dma_wait_for_reg(&FLASH->ACR, mask, acr, 10)) return 0;
        __DSB();
        __ISB();
    }
    MODIFY_REG(RCC->D2CFGR, RCC_D2CFGR_D2PPRE1 | RCC_D2CFGR_D2PPRE2,
               RCC_D2CFGR_D2PPRE1_DIV2 | RCC_D2CFGR_D2PPRE2_DIV2);
    if (!pll_configure(DISPLAY_DMA_CPU200)) return 0;
    if (!DISPLAY_DMA_CPU200) return HSI_HZ;

    MODIFY_REG(RCC->CFGR, RCC_CFGR_SW, RCC_CFGR_SW_PLL1);
    if (!dma_wait_for_reg(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL1, 250)) {
        MODIFY_REG(RCC->CFGR, RCC_CFGR_SW, RCC_CFGR_SW_HSI);
        (void)bringup_wait(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_HSI, 250);
        return 0;
    }
    bringup_tick_start(CORE200);
    RCC->CR |= RCC_CR_CSSHSEON;
    return CORE200;
}
