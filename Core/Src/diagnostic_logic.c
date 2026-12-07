#include "diagnostic_logic.h"
#include <string.h>

bool tick_due(uint32_t now, uint32_t deadline)
{
    return (int32_t)(now - deadline) >= 0;
}

void buttons_sample(ButtonState *state, uint16_t mask, uint32_t now)
{
    state->pressed = 0;
    state->released = 0;
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
        uint16_t bit = BUTTON_BIT(i);
        Debounce *key = &state->debounce[i];
        bool raw = (mask & bit) != 0U;
        if (raw != key->raw_pressed) {
            key->raw_pressed = raw;
            key->changed_at = now;
        }
        if (raw == key->pressed || now - key->changed_at < 25U) continue;

        key->pressed = raw;
        if (raw) {
            state->held |= bit;
            state->pressed |= bit;
            state->seen_press |= bit;
            if (state->count[i] != UINT16_MAX) ++state->count[i];
        } else {
            state->held &= (uint16_t)~bit;
            state->released |= bit;
            state->completed |= state->seen_press & bit;
        }
    }
}

void buttons_reset_test(ButtonState *state)
{
    memset(state->count, 0, sizeof(state->count));
    state->seen_press = 0;
    state->completed = 0;
    state->pressed = 0;
    state->released = 0;
}

unsigned buttons_completed(const ButtonState *state)
{
    unsigned count = 0;
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
        if (state->completed & BUTTON_BIT(i)) ++count;
    }
    return count;
}

static unsigned charge_percent(uint32_t mv)
{
    static const struct { uint16_t mv; uint8_t percent; } points[] = {
        {3300, 0}, {3500, 5}, {3650, 10}, {3730, 20}, {3790, 40},
        {3850, 60}, {3930, 80}, {4100, 95}, {4200, 100}
    };
    for (unsigned i = 1; i < sizeof(points) / sizeof(points[0]); ++i) {
        if (mv <= points[i].mv) {
            if (mv <= points[0].mv) return 0;
            return points[i - 1].percent + (mv - points[i - 1].mv) *
                (points[i].percent - points[i - 1].percent) / (points[i].mv - points[i - 1].mv);
        }
    }
    return 100;
}

BatteryReading battery_calculate(uint16_t raw, uint16_t vref_raw, uint16_t vref_cal)
{
    BatteryReading result = { .raw = raw, .state = FAIL };
    if (!vref_raw || !vref_cal || vref_cal == UINT16_MAX) return result;
    result.reference_mv = (3300U * vref_cal + vref_raw / 2U) / vref_raw;
    if (result.reference_mv < 1700U || result.reference_mv > 3600U) return result;

    result.input_mv = (result.reference_mv * raw + 32767U) / 65535U;
    result.battery_mv = (2U * result.reference_mv * raw + 32767U) / 65535U;
    result.percent = charge_percent(result.battery_mv);
    if (result.battery_mv < 250U) result.state = NOT_CONNECTED;
    else if (result.battery_mv >= 3000U && result.battery_mv <= 4300U) result.state = PASS;
    return result;
}

TestState physical_confirmation(TestState state, bool matched)
{
    if (state != WAIT_CONFIRM) return state;
    return matched ? PASS : FAIL;
}

int run_all_next(unsigned current, unsigned component_count)
{
    return current < component_count && current + 1U < component_count ? (int)(current + 1U) : -1;
}
