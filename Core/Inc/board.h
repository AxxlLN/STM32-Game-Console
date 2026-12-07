#ifndef BOARD_H
#define BOARD_H
#include "main.h"
#include <stdbool.h>

extern volatile uint32_t board_debug_code;
extern uint32_t board_reset_flags;
bool board_clock_init(void);
uint32_t board_apb1_timer_hz(void);
void board_debug(uint32_t code);
const char *board_reset_reason(void);

#endif
