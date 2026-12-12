#ifndef CONSOLE_INPUT_H
#define CONSOLE_INPUT_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT, BUTTON_A, BUTTON_B,
               BUTTON_START, BUTTON_SELECT, BUTTON_L, BUTTON_R, INPUT_BUTTON_COUNT } InputButton;
enum { INPUT_MASK = 1023, INPUT_QUEUE_SIZE = 64 };
typedef enum { BUTTON_PRESS, BUTTON_RELEASE, BUTTON_HOLD, BUTTON_REPEAT } InputEventType;
typedef struct {
    uint32_t timestamp, held_ms;
    uint8_t button, type;
} InputEvent;
typedef struct {
    uint16_t poll_ms, debounce_ms, hold_ms, repeat_delay_ms, repeat_ms;
    uint16_t hold_mask, repeat_mask;
} InputConfig;

typedef struct {
    uint16_t raw, stable, pressed, released, held;
    uint32_t timestamp;
} InputSnapshot;

typedef struct {
    uint32_t press[INPUT_BUTTON_COUNT], release[INPUT_BUTTON_COUNT];
    uint32_t hold[INPUT_BUTTON_COUNT], repeat[INPUT_BUTTON_COUNT], max_hold[INPUT_BUTTON_COUNT];
    uint32_t transitions[INPUT_BUTTON_COUNT], rejected[INPUT_BUTTON_COUNT];
    uint32_t overflows, dropped, high_water, maximum_simultaneous, debounce_max_ms;
} InputCounters;

typedef struct {
    InputConfig config;
    InputSnapshot state;
    InputCounters counts;
    uint32_t raw_since[INPUT_BUTTON_COUNT], pressed_at[INPUT_BUTTON_COUNT], next_repeat[INPUT_BUTTON_COUNT];
    InputEvent queue[INPUT_QUEUE_SIZE];
    uint8_t head, length;
    bool sampled;
    uint32_t (*cycles)(void);
    uint64_t debounce_cycles, event_cycles, queue_cycles;
} Input;

extern const InputConfig input_defaults;
bool input_init(Input *input, const InputConfig *config);
uint16_t input_active_low(uint16_t gpio_c, uint16_t gpio_b);
bool input_update(Input *input, uint16_t raw, uint32_t now_ms);
InputSnapshot input_snapshot(const Input *input);
bool input_is_pressed(const Input *input, InputButton button);
bool input_poll_event(Input *input, InputEvent *event);
void input_clear_events(Input *input);
#endif
