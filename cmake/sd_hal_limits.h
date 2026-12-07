/* Applied only when compiling the STM32Cube SD driver sources. */
#define SDMMC_SWDATATIMEOUT 250U
#define SDMMC_DATATIMEOUT 4000000U
#include "stm32h7xx_hal.h"
#undef SDMMC_CMDTIMEOUT
#define SDMMC_CMDTIMEOUT 100U
#undef SDMMC_STOPTRANSFERTIMEOUT
#define SDMMC_STOPTRANSFERTIMEOUT 250U
