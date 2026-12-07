#include "diagnostic_logic.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); exit(EXIT_FAILURE); } \
} while (0)

static void debounce_and_rollover(void)
{
    ButtonState keys = {0};
    uint32_t first = UINT32_MAX - 19U;
    buttons_sample(&keys, BUTTON_BIT(UP), first - 7U);
    buttons_sample(&keys, 0, first - 4U);
    buttons_sample(&keys, BUTTON_BIT(UP), first);
    buttons_sample(&keys, BUTTON_BIT(UP), first + 24U);
    CHECK(keys.pressed == 0 && keys.count[UP] == 0);
    buttons_sample(&keys, BUTTON_BIT(UP), first + 25U);
    CHECK(keys.pressed == BUTTON_BIT(UP) && keys.count[UP] == 1);
    CHECK(keys.held == BUTTON_BIT(UP) && !keys.released && !keys.completed);
    buttons_sample(&keys, BUTTON_BIT(UP), first + 26U);
    CHECK(!keys.pressed);
    buttons_sample(&keys, 0, first + 30U);
    buttons_sample(&keys, BUTTON_BIT(UP), first + 40U);
    buttons_sample(&keys, 0, first + 50U);
    buttons_sample(&keys, 0, first + 74U);
    CHECK(!keys.released);
    buttons_sample(&keys, 0, first + 75U);
    CHECK(keys.released == BUTTON_BIT(UP) && buttons_completed(&keys) == 1);
}

static void simultaneous_and_reset(void)
{
    ButtonState keys = {0};
    unsigned all = (1U << BUTTON_COUNT) - 1U;
    buttons_sample(&keys, all, 60);
    buttons_sample(&keys, all, 85);
    CHECK(keys.pressed == all && keys.held == all);
    CHECK(keys.seen_press == all && !keys.completed);
    buttons_sample(&keys, BUTTON_BIT(B), 90);
    buttons_sample(&keys, BUTTON_BIT(B), 115);
    CHECK(keys.released == (all & ~BUTTON_BIT(B)));
    CHECK(buttons_completed(&keys) == 9);
    buttons_sample(&keys, 0, 120);
    buttons_sample(&keys, 0, 145);
    CHECK(buttons_completed(&keys) == 10);
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) CHECK(keys.count[i] == 1);

    buttons_sample(&keys, BUTTON_BIT(A), 150);
    buttons_sample(&keys, BUTTON_BIT(A), 175);
    buttons_reset_test(&keys);
    CHECK(!keys.seen_press && !keys.completed && !keys.count[A] && keys.held == BUTTON_BIT(A));
    buttons_sample(&keys, 0, 180);
    buttons_sample(&keys, 0, 205);
    CHECK(keys.released == BUTTON_BIT(A) && buttons_completed(&keys) == 0);
    keys.count[A] = UINT16_MAX;
    buttons_sample(&keys, BUTTON_BIT(A), 210);
    buttons_sample(&keys, BUTTON_BIT(A), 235);
    CHECK(keys.count[A] == UINT16_MAX);
}

static void battery_voltage(void)
{
    BatteryReading reading = battery_calculate(41704, 24000, 24000);
    CHECK(reading.state == PASS && reading.input_mv == 2100 && reading.battery_mv == 4200);
    CHECK(reading.reference_mv == 3300 && reading.percent == 100);
    reading = battery_calculate(41450, 26400, 24000);
    CHECK(reading.state == PASS && reading.reference_mv == 3000 && reading.battery_mv == 3795);
    CHECK(reading.percent >= 40 && reading.percent <= 45);
    CHECK(battery_calculate(0, 24000, 24000).state == NOT_CONNECTED);
    CHECK(battery_calculate(25000, 24000, 24000).state == FAIL);
    CHECK(battery_calculate(65535, 24000, 24000).state == FAIL);
    CHECK(battery_calculate(41000, 0, 24000).state == FAIL);
    CHECK(battery_calculate(41000, 24000, UINT16_MAX).state == FAIL);

    unsigned previous = 0;
    for (uint32_t raw = 0; raw <= UINT16_MAX; raw += 47U) {
        reading = battery_calculate((uint16_t)raw, 24000, 24000);
        CHECK(reading.percent >= previous && reading.percent <= 100);
        previous = reading.percent;
    }
}

static void diagnostic_states(void)
{
    CHECK(physical_confirmation(RUNNING, true) == RUNNING);
    CHECK(physical_confirmation(NOT_TESTED, true) == NOT_TESTED);
    CHECK(physical_confirmation(NOT_CONNECTED, true) == NOT_CONNECTED);
    CHECK(physical_confirmation(WAIT_CONFIRM, true) == PASS);
    CHECK(physical_confirmation(WAIT_CONFIRM, false) == FAIL);
    CHECK(physical_confirmation(FAIL, true) == FAIL);
    CHECK(run_all_next(0, 6) == 1 && run_all_next(4, 6) == 5);
    CHECK(run_all_next(5, 6) == -1 && run_all_next(8, 6) == -1);
    CHECK(tick_due(4, UINT32_MAX - 5U) && !tick_due(UINT32_MAX - 5U, 4));
}

int main(void)
{
    debounce_and_rollover();
    simultaneous_and_reset();
    battery_voltage();
    diagnostic_states();
    puts("4 groups passed");
    return 0;
}
