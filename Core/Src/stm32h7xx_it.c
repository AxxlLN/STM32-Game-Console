#include "board.h"
#include "stm32h7xx_it.h"

volatile uint32_t board_fault_cfsr, board_fault_hfsr, board_fault_bfar;

static void fault(uint32_t code)
{
    board_fault_cfsr = SCB->CFSR;
    board_fault_hfsr = SCB->HFSR;
    board_fault_bfar = SCB->BFAR;
    board_debug(code);
    for (;;) __WFI();
}

void NMI_Handler(void) { fault(0xF01U); }
void HardFault_Handler(void) { fault(0xF02U); }
void MemManage_Handler(void) { fault(0xF03U); }
void BusFault_Handler(void) { fault(0xF04U); }
void UsageFault_Handler(void) { fault(0xF05U); }
void SVC_Handler(void) {}
void DebugMon_Handler(void) {}
void PendSV_Handler(void) {}
void SysTick_Handler(void) { HAL_IncTick(); }
