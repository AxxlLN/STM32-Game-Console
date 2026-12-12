#include "rgb.h"

static void output(Rgb *rgb, uint8_t mask)
{
    mask = rgb->enabled ? mask : 0;
    if (mask == rgb->current) return;
    rgb->current = mask;
    if (rgb->write) rgb->write(mask ^ (rgb->active_low ? RGB_ALL : 0U));
}

void rgb_init(Rgb *rgb, void (*write)(uint8_t), bool active_low)
{
    *rgb = (Rgb){.write=write,.current=255,.enabled=true,.active_low=active_low};
    output(rgb,0);
}

void rgb_set_color(Rgb *rgb, uint8_t r, uint8_t g, uint8_t b)
{
    rgb->mode = RGB_STATIC;
    rgb->color = (r ? RGB_R : 0U) | (g ? RGB_G : 0U) | (b ? RGB_B : 0U);
    output(rgb,rgb->color);
}

void rgb_set_enabled(Rgb *rgb, bool enabled)
{
    rgb->enabled = enabled;
    output(rgb, rgb->mode == RGB_STATIC || rgb->phase < rgb->lit_ms ? rgb->color : rgb->secondary);
}

void rgb_off(Rgb *rgb) { rgb_set_color(rgb,0,0,0); }

bool rgb_pattern(Rgb *rgb, RgbMode mode, uint8_t primary, uint8_t secondary,
                 uint32_t period, uint32_t lit, uint32_t now)
{
    if ((unsigned)mode > RGB_STATUS || ((primary | secondary) & ~RGB_ALL) ||
        (mode != RGB_STATIC && (!period || lit > period || period > UINT16_MAX)))
        return false;
    rgb->mode=mode;
    rgb->color=primary;
    rgb->secondary=mode==RGB_BLINK ? 0 : secondary;
    rgb->period=period;
    rgb->lit_ms=lit;
    rgb->last=now;
    rgb->phase=0;
    if (mode==RGB_STATIC) output(rgb,primary);
    else rgb_update(rgb,now);
    return true;
}

void rgb_update(Rgb *rgb, uint32_t now)
{
    if (rgb->mode == RGB_STATIC) return;
    uint32_t elapsed = now - rgb->last;
    rgb->last=now;
    if (elapsed >= rgb->period) elapsed %= rgb->period;
    rgb->phase += elapsed;
    if (rgb->phase >= rgb->period) rgb->phase -= rgb->period;
    output(rgb, rgb->phase < rgb->lit_ms ? rgb->color : rgb->secondary);
}
