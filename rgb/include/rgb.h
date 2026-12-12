#ifndef CONSOLE_RGB_H
#define CONSOLE_RGB_H
#include <stdbool.h>
#include <stdint.h>

typedef enum { RGB_STATIC, RGB_BLINK, RGB_STATUS } RgbMode;
enum { RGB_R=1, RGB_G=2, RGB_B=4, RGB_ALL=7 };
typedef struct {
    void (*write)(uint8_t high_mask);
    uint32_t period, lit_ms, last, phase;
    uint8_t color, secondary, current;
    RgbMode mode;
    bool enabled, active_low;
} Rgb;
void rgb_init(Rgb *rgb, void (*write)(uint8_t), bool active_low);
void rgb_set_color(Rgb *rgb, uint8_t r, uint8_t g, uint8_t b);
void rgb_set_enabled(Rgb *rgb, bool enabled);
void rgb_off(Rgb *rgb);
bool rgb_pattern(Rgb *rgb, RgbMode mode, uint8_t primary, uint8_t secondary,
                 uint32_t period, uint32_t lit_ms, uint32_t now);
void rgb_update(Rgb *rgb, uint32_t now);
#endif
