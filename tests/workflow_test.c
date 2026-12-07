#include "diagnostics.h"
#include "drivers/audio.h"
#include "drivers/battery.h"
#include "drivers/buttons.h"
#include "drivers/display.h"
#include "drivers/rgb_led.h"
#include "drivers/sdcard.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); exit(EXIT_FAILURE); } \
} while (0)

ButtonState buttons;
BatteryReading battery_reading = { .state = PASS, .battery_mv = 3800 };
uint32_t battery_error, display_error;
volatile uint32_t audio_error;
bool audio_playing;
unsigned audio_volume, audio_frequency;
SDResult sd_result;
static unsigned writes, frames, rgb_transitions, last_color;
static uint32_t tick, playback_end, last_debug;
static uint16_t next_press;

uint32_t HAL_GetTick(void) { return tick; }
void board_debug(uint32_t code) { last_debug = code; }
void buttons_init(void) {}
void buttons_update(uint32_t now) { (void)now; buttons.pressed = next_press; next_press = 0; }
void display_init(uint32_t now) { (void)now; }
void display_update(uint32_t now) { (void)now; }
bool display_ready(void) { return !display_error; }
bool display_frame_sent(void) { return !display_error; }
void display_present(void) {}
void ui_render(void) { if (diagnostics.showing_pattern) ++frames; }
void rgb_init(void) { last_color = RGB_OFF; }
void rgb_set(unsigned color) { if (color != last_color) ++rgb_transitions; last_color = color; }
bool audio_init(void) { return true; }
void audio_start(unsigned tone, uint32_t now) { (void)tone; audio_playing = true; playback_end = now + 100U; }
void audio_stop(void) { audio_playing = false; }
void audio_set_volume(unsigned percent) { audio_volume = percent; }
void audio_update(uint32_t now) { if (audio_playing && tick_due(now, playback_end)) audio_stop(); }
bool battery_init(void) { return true; }
void battery_update(uint32_t now) { (void)now; }
void sd_init(void) {}
void sd_start(void) { sd_result = (SDResult) { .state = RUNNING }; }
void sd_update(void) { sd_result.mounted = true; sd_result.state = PASS; }
void sd_page(unsigned page) { sd_result.page = page; }
bool sd_begin_write(void) { ++writes; return true; }
bool sd_busy(void) { return false; }
void sd_leave(void) { sd_result.mounted = false; }

static void update_until(uint32_t duration)
{
    for (uint32_t i = 0; i < duration; ++i) diagnostics_update(++tick);
}

static void key(enum ButtonId key_id)
{
    next_press = BUTTON_BIT(key_id);
    update_until(1);
}

static void boot_and_single_tests(void)
{
    diagnostics_init(true);
    update_until(10000);
    CHECK(diagnostics.screen == MENU && frames == 9 && rgb_transitions == 8 && last_color == RGB_OFF);
    CHECK(diagnostics.results[DISPLAY].state == WAIT_CONFIRM && diagnostics.results[RGB_LED].state == WAIT_CONFIRM);
    key(A);
    CHECK(diagnostics.screen == DISPLAY && !diagnostics.showing_pattern);
    key(A);
    CHECK(diagnostics.screen == MENU && diagnostics.results[DISPLAY].state == PASS);

    key(DOWN);
    key(DOWN);
    key(A);
    CHECK(diagnostics.screen == RGB_LED && diagnostics.rgb_color == RGB_RED);
    key(L);
    CHECK(diagnostics.rgb_failed == 1U);
    for (unsigned i = 1; i < RGB_COUNT; ++i) key(A);
    CHECK(diagnostics.screen == MENU && diagnostics.results[RGB_LED].state == FAIL);
    CHECK(last_debug == 0x301U && last_color == RGB_OFF);

    key(SELECT);
    CHECK(diagnostics.results[DISPLAY].state == NOT_TESTED && diagnostics.results[RGB_LED].state == NOT_TESTED);
}

static void run_all_and_confirm_sd(void)
{
    key(START);
    CHECK(diagnostics.all && diagnostics.showing_pattern);
    update_until(10000);
    CHECK(diagnostics.screen == DISPLAY && diagnostics.results[DISPLAY].state == WAIT_CONFIRM);
    key(A);
    CHECK(diagnostics.screen == BUTTONS);
    buttons.completed = (1U << BUTTON_COUNT) - 1U;
    update_until(1);
    CHECK(diagnostics.results[BUTTONS].state == PASS);
    key(A);
    for (unsigned i = 0; i < RGB_COUNT; ++i) key(A);
    CHECK(diagnostics.screen == AUDIO && diagnostics.results[RGB_LED].state == PASS);
    key(START);
    CHECK(diagnostics.screen == AUDIO && diagnostics.results[AUDIO].state == RUNNING);
    for (unsigned i = 0; i < TONE_COUNT; ++i) {
        key(A);
        update_until(110);
        key(DOWN);
    }
    CHECK(diagnostics.results[AUDIO].state == WAIT_CONFIRM);
    key(START);
    CHECK(diagnostics.screen == BATTERY);
    update_until(1);
    key(A);
    CHECK(diagnostics.screen == MICROSD);
    update_until(200);
    CHECK(diagnostics.results[MICROSD].state == PASS && writes == 0);
    key(A);
    CHECK(diagnostics.sd_write_prompt && writes == 0);
    key(B);
    CHECK(!diagnostics.sd_write_prompt && writes == 0);
    key(A);
    key(A);
    CHECK(writes == 1);
    update_until(200);
    key(START);
    CHECK(diagnostics.screen == SYSTEM_INFO && writes == 1);
    key(B);
    CHECK(diagnostics.screen == MENU && !diagnostics.all);
}

static void display_transport_failure(void)
{
    diagnostics_init(true);
    display_error = 0x102U;
    update_until(8200);
    CHECK(diagnostics.results[DISPLAY].state == FAIL && diagnostics.screen == MENU);
    CHECK(last_debug == 0x102U && diagnostics.results[RGB_LED].state == WAIT_CONFIRM);
    update_until(300);
    CHECK(last_color == (((tick % 1000U) < 220U) ? RGB_RED : RGB_OFF));
}

int main(void)
{
    boot_and_single_tests();
    run_all_and_confirm_sd();
    display_transport_failure();
    puts("3 workflow scenarios passed");
    return 0;
}
