#ifndef RGB_LED_H
#define RGB_LED_H
#include <stdint.h>

enum { RGB_RED, RGB_GREEN, RGB_BLUE, RGB_YELLOW, RGB_CYAN, RGB_MAGENTA, RGB_WHITE, RGB_OFF, RGB_COUNT };
extern const char *const rgb_names[RGB_COUNT];
void rgb_init(void);
void rgb_set(unsigned color);
uint8_t rgb_levels(void);
#endif
