#include "board.h"

volatile uint32_t board_debug_code;
uint32_t board_reset_flags;

void board_debug(uint32_t code)
{
    board_debug_code = code;
    if ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) &&
        (ITM->TCR & ITM_TCR_ITMENA_Msk) && (ITM->TER & 1U) && ITM->PORT[0].u32) {
        ITM->PORT[0].u32 = code;
    }
}

bool board_clock_init(void)
{
    board_reset_flags = RCC->RSR;
    __HAL_RCC_CLEAR_RESET_FLAGS();

    /* DMA buffers are shared with DMA1. Keep D-cache disabled across boot paths. */
    SCB_DisableDCache();
    SCB_EnableICache();
    if (HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY) != HAL_OK) {
        return false;
    }
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    uint32_t start = HAL_GetTick();
    while (!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {
        if (HAL_GetTick() - start >= 20U) {
            return false;
        }
    }

    RCC_OscInitTypeDef osc = {
        .OscillatorType = RCC_OSCILLATORTYPE_HSE,
        .HSEState = RCC_HSE_ON,
        .PLL = {
            .PLLState = RCC_PLL_ON, .PLLSource = RCC_PLLSOURCE_HSE,
            .PLLM = 5, .PLLN = 160, .PLLP = 2, .PLLQ = 4, .PLLR = 2,
            .PLLRGE = RCC_PLL1VCIRANGE_2, .PLLVCOSEL = RCC_PLL1VCOWIDE,
        },
    };
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        return false;
    }

    RCC_ClkInitTypeDef clocks = {
        .ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_PCLK1 |
                     RCC_CLOCKTYPE_PCLK2 | RCC_CLOCKTYPE_D1PCLK1 | RCC_CLOCKTYPE_D3PCLK1,
        .SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK, .SYSCLKDivider = RCC_SYSCLK_DIV1,
        .AHBCLKDivider = RCC_HCLK_DIV4,
        .APB1CLKDivider = RCC_APB1_DIV2, .APB2CLKDivider = RCC_APB2_DIV2,
        .APB3CLKDivider = RCC_APB3_DIV2, .APB4CLKDivider = RCC_APB4_DIV2,
    };
    if (HAL_RCC_ClockConfig(&clocks, FLASH_LATENCY_2) != HAL_OK) {
        return false;
    }

    __HAL_RCC_TIMCLKPRESCALER(RCC_TIMPRES_DESACTIVATED);
    RCC_PeriphCLKInitTypeDef peripheral = {
        .PeriphClockSelection = RCC_PERIPHCLK_SPI1 | RCC_PERIPHCLK_SDMMC,
        .Spi123ClockSelection = RCC_SPI123CLKSOURCE_PLL,
        .SdmmcClockSelection = RCC_SDMMCCLKSOURCE_PLL,
    };
    return HAL_RCCEx_PeriphCLKConfig(&peripheral) == HAL_OK;
}

uint32_t board_apb1_timer_hz(void)
{
    uint32_t pclk = HAL_RCC_GetPCLK1Freq();
    return pclk == HAL_RCC_GetHCLKFreq() ? pclk : pclk * 2U;
}

const char *board_reset_reason(void)
{
    if (board_reset_flags & RCC_RSR_IWDG1RSTF) return "IWDG";
    if (board_reset_flags & RCC_RSR_WWDG1RSTF) return "WWDG";
    if (board_reset_flags & RCC_RSR_SFTRSTF) return "SOFTWARE";
    if (board_reset_flags & RCC_RSR_PORRSTF) return "POWER-ON";
    if (board_reset_flags & RCC_RSR_BORRSTF) return "BROWNOUT";
    if (board_reset_flags & RCC_RSR_PINRSTF) return "NRST";
    if (board_reset_flags & RCC_RSR_LPWRRSTF) return "LOW POWER";
    return "UNKNOWN";
}
