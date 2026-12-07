#include "diagnostics.h"
#include "board.h"
#include "drivers/audio.h"
#include "drivers/battery.h"
#include "drivers/buttons.h"
#include "drivers/display.h"
#include "drivers/rgb_led.h"
#include "drivers/sdcard.h"
#include "ui.h"
#include <stddef.h>

DiagnosticView diagnostics;
static bool boot_display, boot_rgb, pattern_rendered, pattern_sent, last_audio_playing;
static bool sd_waiting_for_frame, sd_screen_drawn;
static uint32_t rgb_until, pattern_until, button_back_since, ui_tick, last_tick, uptime_remainder;
static unsigned playing_tone;

const char *diagnostics_state_name(TestState state)
{
    static const char *const names[] = {
        "NOT TESTED", "RUNNING", "WAITING FOR CONFIRMATION", "PASS", "FAIL", "NOT CONNECTED"
    };
    return names[state];
}

static void result(enum Screen screen, TestState state, uint32_t code, const char *description)
{
    TestResult *item = &diagnostics.results[screen];
    if (code && code != item->code) board_debug(code);
    *item = (TestResult) { state, code, description };
}

static void start_rgb(uint32_t now)
{
    diagnostics.rgb_color = RGB_RED;
    diagnostics.rgb_confirmed = diagnostics.rgb_failed = 0;
    diagnostics.rgb_auto = true;
    rgb_until = now + 1000U;
    rgb_set(RGB_RED);
    result(RGB_LED, RUNNING, 0, NULL);
}

void diagnostics_init(bool clocks_ok)
{
    diagnostics = (DiagnosticView) { .screen = DISPLAY, .selected = DISPLAY, .clocks_ok = clocks_ok };
    buttons_init();
    rgb_init();
    display_init(HAL_GetTick());
    diagnostics.battery_initialized = battery_init();
    diagnostics.audio_initialized = audio_init();
    sd_init();

    if (!clocks_ok) {
        board_debug(0x100U);
    }
    boot_rgb = boot_display = diagnostics.showing_pattern = true;
    start_rgb(HAL_GetTick());
    result(DISPLAY, RUNNING, 0, NULL);
    last_tick = HAL_GetTick();
}

static void select_screen(enum Screen screen, uint32_t now, bool restart)
{
    diagnostics.screen = screen;
    ui_tick = now;
    switch (screen) {
    case DISPLAY:
        if (display_error) break;
        if (restart || diagnostics.results[DISPLAY].state != WAIT_CONFIRM) {
            diagnostics.pattern = 0;
            diagnostics.showing_pattern = true;
            pattern_rendered = pattern_sent = false;
            result(DISPLAY, RUNNING, 0, NULL);
        }
        break;
    case BUTTONS:
        buttons_reset_test(&buttons);
        button_back_since = now;
        result(BUTTONS, RUNNING, 0, NULL);
        break;
    case RGB_LED:
        if (restart || diagnostics.results[RGB_LED].state != WAIT_CONFIRM) {
            start_rgb(now);
        } else {
            diagnostics.rgb_color = RGB_RED;
            rgb_set(RGB_RED);
        }
        break;
    case AUDIO:
        diagnostics.tone = TONE_440;
        diagnostics.audio_completed = 0;
        last_audio_playing = false;
        if (!audio_error) result(AUDIO, RUNNING, 0, NULL);
        break;
    case BATTERY:
        result(BATTERY, RUNNING, 0, NULL);
        break;
    case MICROSD:
        diagnostics.sd_write_prompt = false;
        sd_start();
        sd_waiting_for_frame = true;
        sd_screen_drawn = false;
        result(MICROSD, RUNNING, 0, NULL);
        break;
    default:
        break;
    }
}

static void menu(uint32_t now)
{
    switch (diagnostics.screen) {
    case DISPLAY: diagnostics.showing_pattern = false; break;
    case AUDIO: audio_stop(); break;
    case MICROSD: sd_leave(); break;
    case RGB_LED: if (!boot_rgb) { diagnostics.rgb_auto = false; rgb_set(RGB_OFF); } break;
    default: break;
    }
    if (diagnostics.screen < COMPONENT_COUNT &&
        diagnostics.results[diagnostics.screen].state == RUNNING &&
        !(diagnostics.screen == RGB_LED && boot_rgb)) {
        result(diagnostics.screen, NOT_TESTED, 0, NULL);
    }
    diagnostics.screen = MENU;
    diagnostics.all = false;
    ui_tick = now;
}

static void advance(uint32_t now)
{
    if (!diagnostics.all) {
        menu(now);
        return;
    }
    int next = run_all_next(diagnostics.screen, COMPONENT_COUNT);
    if (diagnostics.screen == RGB_LED) rgb_set(RGB_OFF);
    if (diagnostics.screen == AUDIO) audio_stop();
    if (diagnostics.screen == MICROSD) sd_leave();
    select_screen(next < 0 ? SYSTEM_INFO : (enum Screen)next, now, true);
}

static void confirmation(enum Screen screen, bool matched, uint32_t now)
{
    TestState state = physical_confirmation(diagnostics.results[screen].state, matched);
    if (state != PASS && state != FAIL) return;
    uint32_t code = screen == DISPLAY ? 0x103U : screen == RGB_LED ? 0x301U : 0x404U;
    result(screen, state, matched ? 0U : code,
           matched ? NULL : "USER REPORTED A MISMATCH");
    advance(now);
}

static void display_test(uint32_t now)
{
    if (display_error) {
        result(DISPLAY, FAIL, display_error, display_error == 0x101U ? "SPI INIT/CLOCK" : "SPI TRANSFER TIMEOUT OR ERROR");
        if (diagnostics.screen == DISPLAY) menu(now);
        boot_display = false;
    }
    if (!diagnostics.showing_pattern || !pattern_rendered || !display_frame_sent()) return;
    if (!pattern_sent) {
        pattern_sent = true;
        pattern_until = now + 1000U;
    }
    if (!tick_due(now, pattern_until)) return;
    if (++diagnostics.pattern < DISPLAY_PATTERN_COUNT) {
        pattern_rendered = pattern_sent = false;
        ui_tick = now;
        return;
    }

    diagnostics.showing_pattern = false;
    result(DISPLAY, WAIT_CONFIRM, 0, NULL);
    if (boot_display || !diagnostics.all) {
        menu(now);
        diagnostics.selected = DISPLAY;
    }
    boot_display = false;
}

static void rgb_test(uint32_t now)
{
    if (diagnostics.rgb_auto && tick_due(now, rgb_until)) {
        if (diagnostics.rgb_color + 1U == RGB_COUNT) {
            boot_rgb = diagnostics.rgb_auto = false;
            result(RGB_LED, WAIT_CONFIRM, 0, NULL);
        } else {
            rgb_set(++diagnostics.rgb_color);
            rgb_until = now + 1000U;
        }
    }
    if (display_error && !boot_rgb && diagnostics.screen != RGB_LED) {
        rgb_set((now % 1000U) < 220U ? RGB_RED : RGB_OFF);
    }
}

static void poll_audio(void)
{
    if (audio_error) {
        result(AUDIO, FAIL, audio_error, audio_error == 0x401U ? "DAC/TIM6/DMA INIT" :
                audio_error == 0x403U ? "DAC DMA UNDERRUN" : "DAC DMA TRANSFER ERROR");
    } else if (last_audio_playing && !audio_playing && diagnostics.screen == AUDIO) {
        diagnostics.audio_completed |= 1U << playing_tone;
        if (diagnostics.audio_completed == (1U << TONE_COUNT) - 1U &&
            diagnostics.results[AUDIO].state == RUNNING) {
            result(AUDIO, WAIT_CONFIRM, 0, NULL);
        }
    }
    last_audio_playing = audio_playing;
}

static void poll_battery(void)
{
    if (diagnostics.screen != BATTERY) return;
    TestState state = battery_error ? FAIL : battery_reading.state;
    const char *desc = NULL;
    switch (battery_error) {
    case 0x501: desc = "ADC CLOCK OR CALIBRATION"; break;
    case 0x502: desc = "ADC CONVERSION TIMEOUT/ERROR"; break;
    case 0x503: desc = "INVALID VREFINT READING"; break;
    case 0x504: desc = "CELL VOLTAGE OUT OF RANGE"; break;
    default: if (state == NOT_CONNECTED) desc = "NO SIGNAL FROM DIVIDER"; break;
    }
    result(BATTERY, state, state == NOT_CONNECTED ? 0x505U : battery_error, desc);
}

static void poll_sd(void)
{
    if (diagnostics.screen != MICROSD) return;
    uint32_t code = sd_result.error;
    const char *description = NULL;
    switch (code) {
    case 0x601: description = "NO CARD OR NO RESPONSE"; break;
    case 0x602: description = "SDMMC INIT OR CLOCK"; break;
    case 0x603: description = "CARD INFO INVALID"; break;
    case 0x604: description = "FAT32 MOUNT FAILED"; break;
    case 0x605: description = "ROOT DIRECTORY READ FAILED"; break;
    case 0x606: description = "SEQUENTIAL READ FAILED"; break;
    case 0x608: description = "CARD I/O FAILED DURING WRITE"; break;
    default: break;
    }
    TestState state = sd_result.state;
    if (sd_result.write_state == FAIL && !code) {
        code = sd_result.write_error;
        switch (code) {
        case 0x610: description = "TEMP FILE CREATE FAILED"; break;
        case 0x611: description = "TEMP FILE WRITE FAILED"; break;
        case 0x612: description = "TEMP FILE CLOSE FAILED"; break;
        case 0x613: description = "TEMP FILE READBACK FAILED"; break;
        case 0x614: description = "TEMP FILE CONTENT MISMATCH"; break;
        case 0x615: description = "TEMP FILE DELETE FAILED"; break;
        case 0x616: description = "CARD REMOVED DURING WRITE"; break;
        default: description = "OPTIONAL WRITE TEST FAILED"; break;
        }
        state = FAIL;
    }
    if (sd_result.writing) state = RUNNING;
    else if (diagnostics.sd_write_prompt) state = WAIT_CONFIRM;
    result(MICROSD, state, code, description);
}

static void handle_menu(uint16_t press, uint32_t now)
{
    if (press & BUTTON_BIT(SELECT)) {
        for (unsigned i = 0; i < COMPONENT_COUNT; ++i) diagnostics.results[i] = (TestResult) {0};
        diagnostics.rgb_confirmed = diagnostics.rgb_failed = diagnostics.audio_completed = 0;
        if (boot_rgb) {
            boot_rgb = diagnostics.rgb_auto = false;
            rgb_set(RGB_OFF);
        }
        return;
    }
    if (press & BUTTON_BIT(UP)) diagnostics.selected = diagnostics.selected == DISPLAY ? RUN_ALL : diagnostics.selected - 1;
    if (press & BUTTON_BIT(DOWN)) diagnostics.selected = diagnostics.selected == RUN_ALL ? DISPLAY : diagnostics.selected + 1;
    if ((press & BUTTON_BIT(START)) || ((press & BUTTON_BIT(A)) && diagnostics.selected == RUN_ALL)) {
        diagnostics.all = true;
        select_screen(DISPLAY, now, true);
    } else if (press & BUTTON_BIT(A)) {
        select_screen(diagnostics.selected, now, false);
    }
}

static void handle_buttons(uint16_t press, uint32_t now)
{
    const unsigned exit_keys = BUTTON_BIT(B) | BUTTON_BIT(SELECT);
    if (!(buttons.held & exit_keys) || (press & exit_keys)) button_back_since = now;
    if ((buttons.held & exit_keys) && now - button_back_since >= 1500U) {
        if (buttons_completed(&buttons) < BUTTON_COUNT) {
            result(BUTTONS, FAIL, 0x201U, "INCOMPLETE PRESS AND RELEASE TEST");
        }
        advance(now);
        return;
    }
    if (buttons_completed(&buttons) == BUTTON_COUNT) {
        bool already_passed = diagnostics.results[BUTTONS].state == PASS;
        result(BUTTONS, PASS, 0, NULL);
        if (already_passed && (press & BUTTON_BIT(A))) advance(now);
        else if (already_passed && (press & BUTTON_BIT(B))) menu(now);
    }
}

static void handle_rgb(uint16_t press, uint32_t now)
{
    if (press & (BUTTON_BIT(LEFT) | BUTTON_BIT(RIGHT) | BUTTON_BIT(A) | BUTTON_BIT(L))) {
        diagnostics.rgb_auto = boot_rgb = false;
        if (diagnostics.results[RGB_LED].state == RUNNING) result(RGB_LED, WAIT_CONFIRM, 0, NULL);
    }
    if (press & BUTTON_BIT(LEFT)) diagnostics.rgb_color = (diagnostics.rgb_color + RGB_COUNT - 1U) % RGB_COUNT;
    if (press & BUTTON_BIT(RIGHT)) diagnostics.rgb_color = (diagnostics.rgb_color + 1U) % RGB_COUNT;
    if (press & (BUTTON_BIT(A) | BUTTON_BIT(L))) {
        unsigned bit = 1U << diagnostics.rgb_color;
        diagnostics.rgb_confirmed &= ~bit;
        diagnostics.rgb_failed &= ~bit;
        if (press & BUTTON_BIT(L)) diagnostics.rgb_failed |= bit;
        else diagnostics.rgb_confirmed |= bit;
        if ((diagnostics.rgb_confirmed | diagnostics.rgb_failed) == (1U << RGB_COUNT) - 1U) {
            result(RGB_LED, WAIT_CONFIRM, 0, NULL);
            confirmation(RGB_LED, diagnostics.rgb_failed == 0, now);
            return;
        }
        diagnostics.rgb_color = (diagnostics.rgb_color + 1U) % RGB_COUNT;
        for (unsigned i = 0; i < RGB_COUNT; ++i) {
            if (!((diagnostics.rgb_confirmed | diagnostics.rgb_failed) & (1U << diagnostics.rgb_color))) break;
            diagnostics.rgb_color = (diagnostics.rgb_color + 1U) % RGB_COUNT;
        }
    }
    rgb_set(diagnostics.rgb_color);
}

static void handle_audio(uint16_t press, uint32_t now)
{
    if (press & BUTTON_BIT(B)) {
        if (!audio_playing) {
            menu(now);
        } else {
            audio_stop();
            last_audio_playing = false;
        }
        return;
    }
    if (press & BUTTON_BIT(UP)) diagnostics.tone = (diagnostics.tone + TONE_COUNT - 1U) % TONE_COUNT;
    if (press & BUTTON_BIT(DOWN)) diagnostics.tone = (diagnostics.tone + 1U) % TONE_COUNT;
    if (press & BUTTON_BIT(LEFT)) audio_set_volume(audio_volume > 5U ? audio_volume - 5U : 0U);
    if (press & BUTTON_BIT(RIGHT)) audio_set_volume(audio_volume + 5U);
    if (press & BUTTON_BIT(A)) {
        playing_tone = diagnostics.tone;
        audio_start(playing_tone, now);
        last_audio_playing = audio_playing;
    }
    if (press & BUTTON_BIT(START)) confirmation(AUDIO, true, now);
    if (press & BUTTON_BIT(L) && !audio_error) {
        result(AUDIO, WAIT_CONFIRM, 0, NULL);
        confirmation(AUDIO, false, now);
    }
}

static void handle_sd(uint16_t press, uint32_t now)
{
    if (sd_result.writing) return;
    if (diagnostics.sd_write_prompt) {
        if (press & BUTTON_BIT(B)) diagnostics.sd_write_prompt = false;
        else if (press & BUTTON_BIT(A)) {
            diagnostics.sd_write_prompt = false;
            if (sd_begin_write()) {
                sd_waiting_for_frame = true;
                sd_screen_drawn = false;
                ui_tick = now;
            }
        }
        return;
    }
    if (press & BUTTON_BIT(B)) { menu(now); return; }
    if (sd_busy()) return;
    if (diagnostics.all && (press & BUTTON_BIT(START))) { advance(now); return; }
    if (press & BUTTON_BIT(SELECT)) {
        sd_start();
        sd_waiting_for_frame = true;
        sd_screen_drawn = false;
        ui_tick = now;
    } else if ((press & BUTTON_BIT(A)) && sd_result.mounted && !sd_result.stranded_file) {
        diagnostics.sd_write_prompt = true;
    } else if ((press & BUTTON_BIT(UP)) && sd_result.page) {
        sd_page(sd_result.page - 1U);
    } else if ((press & BUTTON_BIT(DOWN)) && sd_result.more) {
        sd_page(sd_result.page + 1U);
    }
}

static void handle_input(uint32_t now)
{
    uint16_t press = buttons.pressed;
    switch (diagnostics.screen) {
    case MENU: handle_menu(press, now); break;
    case BUTTONS: handle_buttons(press, now); break;
    case AUDIO: handle_audio(press, now); break;
    case MICROSD: handle_sd(press, now); break;
    default:
        if (press & BUTTON_BIT(B)) { menu(now); boot_display = false; return; }
        switch (diagnostics.screen) {
        case DISPLAY:
            if (!diagnostics.showing_pattern) {
                if (press & BUTTON_BIT(A)) confirmation(DISPLAY, true, now);
                else if (press & BUTTON_BIT(L)) confirmation(DISPLAY, false, now);
                else if (press & BUTTON_BIT(SELECT)) select_screen(DISPLAY, now, true);
            }
            break;
        case RGB_LED: handle_rgb(press, now); break;
        case BATTERY:
            if ((press & BUTTON_BIT(A)) && diagnostics.results[BATTERY].state >= PASS) advance(now);
            break;
        default: break;
        }
        break;
    }
}

void diagnostics_update(uint32_t now)
{
    uptime_remainder += now - last_tick;
    last_tick = now;
    diagnostics.uptime_seconds += uptime_remainder / 1000U;
    uptime_remainder %= 1000U;

    buttons_update(now);
    display_update(now);
    audio_update(now);
    battery_update(now);
    display_test(now);
    rgb_test(now);
    poll_audio();
    poll_battery();
    poll_sd();
    handle_input(now);

    /* Let the status reach the panel before a synchronous FatFs or card operation. */
    if (diagnostics.screen == MICROSD) {
        if (sd_waiting_for_frame && (display_error || (sd_screen_drawn && display_frame_sent()))) {
            sd_waiting_for_frame = false;
        }
        if (!sd_waiting_for_frame) sd_update();
    }

    if (display_frame_sent() && tick_due(now, ui_tick)) {
        ui_tick = now + 80U;
        if (!diagnostics.showing_pattern || !pattern_rendered) {
            ui_render();
            display_present();
            if (diagnostics.showing_pattern) pattern_rendered = true;
            if (diagnostics.screen == MICROSD) sd_screen_drawn = true;
        }
    }
}
