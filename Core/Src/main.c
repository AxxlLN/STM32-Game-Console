#include "board.h"
#if HARDWARE_TEST_FIRMWARE
#include "diagnostics.h"
#endif

int main(void)
{
    SCB->VTOR = FLASH_BASE;
    __DSB();
    __ISB();
    HAL_Init();
    bool clocks_ok = board_clock_init();
#if HARDWARE_TEST_FIRMWARE
    diagnostics_init(clocks_ok);
    for (;;) {
        diagnostics_update(HAL_GetTick());
    }
#else
    if (!clocks_ok) board_debug(0x100U);
    for (;;) {
        __WFI();
    }
#endif
}

void Error_Handler(void)
{
    board_debug(0x1FFU);
}
