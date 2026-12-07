#ifndef DIAGNOSTIC_LOGIC_H
#define DIAGNOSTIC_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

enum ButtonId { UP, DOWN, LEFT, RIGHT, A, B, START, SELECT, L, R, BUTTON_COUNT };
#define BUTTON_BIT(id) (1U << (id))

typedef struct {
    uint32_t changed_at;
    bool raw_pressed;
    bool pressed;
} Debounce;

typedef struct {
    Debounce debounce[BUTTON_COUNT];
    uint16_t count[BUTTON_COUNT];
    uint16_t pressed, released, held, seen_press, completed;
} ButtonState;

typedef enum { NOT_TESTED, RUNNING, WAIT_CONFIRM, PASS, FAIL, NOT_CONNECTED } TestState;

typedef struct {
    uint32_t raw, reference_mv, input_mv, battery_mv;
    unsigned percent;
    TestState state;
} BatteryReading;

bool tick_due(uint32_t now, uint32_t deadline);
void buttons_sample(ButtonState *state, uint16_t mask, uint32_t now);
void buttons_reset_test(ButtonState *state);
unsigned buttons_completed(const ButtonState *state);
BatteryReading battery_calculate(uint16_t raw, uint16_t vref_raw, uint16_t vref_cal);
TestState physical_confirmation(TestState state, bool matched);
int run_all_next(unsigned current, unsigned component_count);

#endif
