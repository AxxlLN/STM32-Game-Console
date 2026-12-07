#ifndef BATTERY_H
#define BATTERY_H
#include "diagnostic_logic.h"

extern BatteryReading battery_reading;
extern uint32_t battery_error;
bool battery_init(void);
void battery_update(uint32_t now);
#endif
