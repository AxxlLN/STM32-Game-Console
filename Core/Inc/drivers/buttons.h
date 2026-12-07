#ifndef BUTTONS_H
#define BUTTONS_H
#include "diagnostic_logic.h"

extern ButtonState buttons;
extern const char *const button_names[BUTTON_COUNT];
extern const char *const button_pins[BUTTON_COUNT];
void buttons_init(void);
void buttons_update(uint32_t now);

#endif
