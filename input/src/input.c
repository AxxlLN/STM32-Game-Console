#include "input.h"

const InputConfig input_defaults = {1,10,500,400,80,INPUT_MASK,INPUT_MASK};

bool input_init(Input *input, const InputConfig *config)
{
    if (!input || !config || !config->poll_ms || (config->hold_mask & ~INPUT_MASK) ||
        (config->repeat_mask & ~INPUT_MASK) || (config->repeat_mask && !config->repeat_ms))
        return false;
    *input = (Input){0};
    input->config = *config;
    return true;
}

uint16_t input_active_low(uint16_t c, uint16_t b)
{
    return ((uint16_t)~c & 0xffU) | (((uint16_t)~b >> 10 & 3U) << 8);
}

static unsigned index_at(const Input *input, unsigned offset)
{
    return (input->head + offset) & (INPUT_QUEUE_SIZE - 1U);
}

static void enqueue(Input *input, InputEvent event)
{
    /* Reserve the final 16 slots for edges even under a repeat storm. */
    bool repeat = event.type == BUTTON_REPEAT;
    if (repeat && input->length >= INPUT_QUEUE_SIZE - 16U) {
        ++input->counts.overflows;
        ++input->counts.dropped;
        return;
    }
    if (input->length == INPUT_QUEUE_SIZE) {
        ++input->counts.overflows;
        ++input->counts.dropped;
        if (event.type == BUTTON_HOLD) return;
        unsigned i = 0;
        while (i < input->length && input->queue[index_at(input,i)].type != BUTTON_REPEAT) ++i;
        if (i == input->length) {
            input->head = index_at(input,1);
        } else {
            for (; i + 1U < input->length; ++i)
                input->queue[index_at(input,i)] = input->queue[index_at(input,i+1U)];
        }
        --input->length;
    }
    input->queue[index_at(input,input->length++)] = event;
    if (input->length > input->counts.high_water) input->counts.high_water = input->length;
}

static void emit(Input *input, unsigned button, InputEventType type, uint32_t now, uint32_t held)
{
    uint32_t start = input->cycles ? input->cycles() : 0;
    enqueue(input, (InputEvent){now,held,button,type});
    if (input->cycles) input->queue_cycles += input->cycles() - start;
}

bool input_update(Input *input, uint16_t raw, uint32_t now)
{
    if (!input || !input->config.poll_ms) return false;
    InputSnapshot *s = &input->state;
    if (input->sampled && now - s->timestamp < input->config.poll_ms) return false;
    input->sampled = true;
    s->timestamp = now;
    raw &= INPUT_MASK;
    uint32_t start = input->cycles ? input->cycles() : 0;
    uint16_t changed = raw ^ s->raw, previous = s->stable;
    for (unsigned n = 0; n < INPUT_BUTTON_COUNT; ++n) {
        unsigned bit = 1U << n;
        if (changed & bit) {
            if ((s->raw ^ s->stable) & bit) ++input->counts.rejected[n];
            ++input->counts.transitions[n];
            input->raw_since[n] = now;
        }
        if (((raw ^ s->stable) & bit) && now - input->raw_since[n] >= input->config.debounce_ms) {
            s->stable ^= bit;
            uint32_t delay = now - input->raw_since[n];
            if (delay > input->counts.debounce_max_ms) input->counts.debounce_max_ms = delay;
        }
    }
    s->raw = raw;
    s->pressed = s->stable & ~previous;
    s->released = previous & ~s->stable;
    if (input->cycles) {
        input->debounce_cycles += input->cycles() - start;
        start = input->cycles();
    }
    unsigned simultaneous = 0;
    for (unsigned n = 0; n < INPUT_BUTTON_COUNT; ++n) {
        unsigned bit = 1U << n;
        if (s->pressed & bit) {
            input->pressed_at[n] = now;
            input->next_repeat[n] = now + input->config.repeat_delay_ms;
            ++input->counts.press[n];
            emit(input, n, BUTTON_PRESS, now, 0);
        }
        uint32_t duration = now - input->pressed_at[n];
        if (s->released & bit) {
            s->held &= ~bit;
            ++input->counts.release[n];
            emit(input, n, BUTTON_RELEASE, now, duration);
        }
        if (!(s->stable & bit) && !(s->released & bit)) continue;
        if (duration > input->counts.max_hold[n]) input->counts.max_hold[n] = duration;
        if (!(s->stable & bit)) continue;
        ++simultaneous;
        if ((input->config.hold_mask & bit) && !(s->held & bit) && duration >= input->config.hold_ms) {
            s->held |= bit;
            ++input->counts.hold[n];
            emit(input, n, BUTTON_HOLD, now, duration);
        }
        if ((input->config.repeat_mask & bit) && (int32_t)(now - input->next_repeat[n]) >= 0) {
            uint32_t late = now - input->next_repeat[n];
            input->next_repeat[n] = now + input->config.repeat_ms - late % input->config.repeat_ms;
            ++input->counts.repeat[n];
            emit(input, n, BUTTON_REPEAT, now, duration);
        }
    }
    if (simultaneous > input->counts.maximum_simultaneous)
        input->counts.maximum_simultaneous = simultaneous;
    if (input->cycles) input->event_cycles += input->cycles() - start;
    return true;
}

InputSnapshot input_snapshot(const Input *input)
{
    return input ? input->state : (InputSnapshot){0};
}

bool input_is_pressed(const Input *input, InputButton button)
{
    return input && (unsigned)button < INPUT_BUTTON_COUNT && (input->state.stable & (1U << button));
}

bool input_poll_event(Input *input, InputEvent *event)
{
    if (!input || !event || !input->length) return false;
    *event = input->queue[input->head];
    input->head = index_at(input,1);
    --input->length;
    return true;
}

void input_clear_events(Input *input)
{
    if (input) { input->head = 0; input->length = 0; }
}
