#ifndef DIAGNOSTICS_H
#define DIAGNOSTICS_H
#include "diagnostic_logic.h"

enum Screen { DISPLAY, BUTTONS, RGB_LED, AUDIO, BATTERY, MICROSD, SYSTEM_INFO, RUN_ALL, MENU };
#define COMPONENT_COUNT SYSTEM_INFO
#define DISPLAY_PATTERN_COUNT 9U

typedef struct {
    TestState state;
    uint32_t code;
    const char *description;
} TestResult;

typedef struct {
    enum Screen screen, selected;
    TestResult results[COMPONENT_COUNT];
    bool all, clocks_ok, battery_initialized, audio_initialized;
    bool showing_pattern, rgb_auto, sd_write_prompt;
    unsigned pattern, rgb_color, rgb_confirmed, rgb_failed, tone, audio_completed;
    uint32_t uptime_seconds;
} DiagnosticView;

extern DiagnosticView diagnostics;
void diagnostics_init(bool clocks_ok);
void diagnostics_update(uint32_t now);
const char *diagnostics_state_name(TestState state);

#endif
