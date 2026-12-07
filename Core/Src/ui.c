#include "ui.h"
#include "diagnostics.h"
#include "board.h"
#include "drivers/audio.h"
#include "drivers/battery.h"
#include "drivers/buttons.h"
#include "drivers/display.h"
#include "drivers/rgb_led.h"
#include "drivers/sdcard.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum {
    BLACK = 0x0000, WHITE = 0xFFFF, RED = 0xF800, GREEN = 0x07E0, BLUE = 0x001F,
    YELLOW = 0xFFE0, CYAN = 0x07FF, MAGENTA = 0xF81F,
    BG = 0x0862, PANEL = 0x1927, MUTED = 0xAD75, ACCENT = 0x5E7F
};

static const char *const labels[] = {
    "DISPLAY", "BUTTONS", "RGB LED", "AUDIO", "BATTERY", "MICROSD", "SYSTEM INFORMATION", "RUN ALL TESTS"
};

static void rect(int x, int y, int w, int h, uint16_t color)
{
    for (int row = y; row < y + h && row < TFT_HEIGHT; ++row) {
        for (int col = x; col < x + w && col < TFT_WIDTH; ++col) {
            display_canvas[row][col] = color;
        }
    }
}

static void clear(uint16_t color) { rect(0, 0, TFT_WIDTH, TFT_HEIGHT, color); }

static const uint8_t font[96][7] = {
    ['A' - 32] = { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 },
    ['B' - 32] = { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E },
    ['C' - 32] = { 0x0F, 0x10, 0x10, 0x10, 0x10, 0x10, 0x0F },
    ['D' - 32] = { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E },
    ['E' - 32] = { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F },
    ['F' - 32] = { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 },
    ['G' - 32] = { 0x0F, 0x10, 0x10, 0x17, 0x11, 0x11, 0x0F },
    ['H' - 32] = { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 },
    ['I' - 32] = { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E },
    ['J' - 32] = { 0x07, 0x02, 0x02, 0x02, 0x12, 0x12, 0x0C },
    ['K' - 32] = { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 },
    ['L' - 32] = { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F },
    ['M' - 32] = { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 },
    ['N' - 32] = { 0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11 },
    ['O' - 32] = { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },
    ['P' - 32] = { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 },
    ['Q' - 32] = { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D },
    ['R' - 32] = { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 },
    ['S' - 32] = { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E },
    ['T' - 32] = { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 },
    ['U' - 32] = { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },
    ['V' - 32] = { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 },
    ['W' - 32] = { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A },
    ['X' - 32] = { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 },
    ['Y' - 32] = { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 },
    ['Z' - 32] = { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F },
    ['0' - 32] = { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E },
    ['1' - 32] = { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },
    ['2' - 32] = { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F },
    ['3' - 32] = { 0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E },
    ['4' - 32] = { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 },
    ['5' - 32] = { 0x1F, 0x10, 0x10, 0x1E, 0x01, 0x01, 0x1E },
    ['6' - 32] = { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E },
    ['7' - 32] = { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 },
    ['8' - 32] = { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },
    ['9' - 32] = { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C },
    ['.' - 32] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C },
    [':' - 32] = { 0x00, 0x04, 0x04, 0x00, 0x04, 0x04, 0x00 },
    ['/' - 32] = { 0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x10 },
    ['-' - 32] = { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 },
    ['_' - 32] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F },
    ['+' - 32] = { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 },
    ['%' - 32] = { 0x11, 0x02, 0x04, 0x04, 0x08, 0x10, 0x11 },
    ['(' - 32] = { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 },
    [')' - 32] = { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 },
    ['?' - 32] = { 0x0E, 0x11, 0x01, 0x06, 0x04, 0x00, 0x04 },
    ['>' - 32] = { 0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08 },
    ['<' - 32] = { 0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02 },
    ['!' - 32] = { 0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04 },
    ['#' - 32] = { 0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A },
    ['~' - 32] = { 0x00, 0x00, 0x09, 0x16, 0x00, 0x00, 0x00 },
    ['[' - 32] = { 0x0E, 0x08, 0x08, 0x08, 0x08, 0x08, 0x0E },
    [']' - 32] = { 0x0E, 0x02, 0x02, 0x02, 0x02, 0x02, 0x0E },
    ['=' - 32] = { 0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00 },
    ['a' - 32] = { 0x00, 0x00, 0x0E, 0x01, 0x0F, 0x11, 0x0F },
    ['b' - 32] = { 0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x1E },
    ['c' - 32] = { 0x00, 0x00, 0x0E, 0x11, 0x10, 0x11, 0x0E },
    ['d' - 32] = { 0x01, 0x01, 0x0D, 0x13, 0x11, 0x11, 0x0F },
    ['e' - 32] = { 0x00, 0x00, 0x0E, 0x11, 0x1F, 0x10, 0x0F },
    ['f' - 32] = { 0x06, 0x09, 0x08, 0x1C, 0x08, 0x08, 0x08 },
    ['g' - 32] = { 0x00, 0x00, 0x0F, 0x11, 0x0F, 0x01, 0x0E },
    ['h' - 32] = { 0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11 },
    ['i' - 32] = { 0x04, 0x00, 0x0C, 0x04, 0x04, 0x04, 0x0E },
    ['j' - 32] = { 0x02, 0x00, 0x06, 0x02, 0x02, 0x12, 0x0C },
    ['k' - 32] = { 0x10, 0x10, 0x12, 0x14, 0x18, 0x14, 0x12 },
    ['l' - 32] = { 0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E },
    ['m' - 32] = { 0x00, 0x00, 0x1A, 0x15, 0x15, 0x11, 0x11 },
    ['n' - 32] = { 0x00, 0x00, 0x16, 0x19, 0x11, 0x11, 0x11 },
    ['o' - 32] = { 0x00, 0x00, 0x0E, 0x11, 0x11, 0x11, 0x0E },
    ['p' - 32] = { 0x00, 0x00, 0x1E, 0x11, 0x1E, 0x10, 0x10 },
    ['q' - 32] = { 0x00, 0x00, 0x0F, 0x11, 0x0F, 0x01, 0x01 },
    ['r' - 32] = { 0x00, 0x00, 0x16, 0x19, 0x10, 0x10, 0x10 },
    ['s' - 32] = { 0x00, 0x00, 0x0F, 0x10, 0x0E, 0x01, 0x1E },
    ['t' - 32] = { 0x08, 0x08, 0x1E, 0x08, 0x08, 0x09, 0x06 },
    ['u' - 32] = { 0x00, 0x00, 0x11, 0x11, 0x11, 0x13, 0x0D },
    ['v' - 32] = { 0x00, 0x00, 0x11, 0x11, 0x11, 0x0A, 0x04 },
    ['w' - 32] = { 0x00, 0x00, 0x11, 0x11, 0x15, 0x15, 0x0A },
    ['x' - 32] = { 0x00, 0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11 },
    ['y' - 32] = { 0x00, 0x00, 0x11, 0x11, 0x0F, 0x01, 0x0E },
    ['z' - 32] = { 0x00, 0x00, 0x1F, 0x02, 0x04, 0x08, 0x1F },
};

static void text(int x, int y, unsigned size, uint16_t color, const char *message)
{
    for (; *message && x < TFT_WIDTH; ++message, x += 6 * (int)size) {
        unsigned char c = (unsigned char)*message;
        if (c < ' ' || c > '~' || (c != ' ' && !font[c - 32][0] &&
            !font[c - 32][1] && !font[c - 32][2] && !font[c - 32][3] &&
            !font[c - 32][4] && !font[c - 32][5] && !font[c - 32][6])) c = '?';
        for (unsigned row = 0; row < 7; ++row) {
            for (unsigned column = 0; column < 5; ++column) {
                if (font[c - 32][row] & (0x10U >> column)) {
                    rect(x + (int)(column * size), y + (int)(row * size), (int)size, (int)size, color);
                }
            }
        }
    }
}

static void line(int x, int y, uint16_t color, const char *format, ...)
    __attribute__((format(printf, 4, 5)));

static void line(int x, int y, uint16_t color, const char *format, ...)
{
    char message[56];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    text(x, y, 1, color, message);
}

static uint16_t state_color(TestState state)
{
    switch (state) {
    case PASS: return GREEN;
    case FAIL: return RED;
    case RUNNING: case WAIT_CONFIRM: return YELLOW;
    default: return MUTED;
    }
}

static void chrome(const char *title)
{
    clear(BG);
    rect(0, 0, TFT_WIDTH, 32, PANEL);
    text(9, 9, 2, WHITE, title);
}

static void footer(const char *controls, const char *more)
{
    rect(0, 211, TFT_WIDTH, 29, PANEL);
    text(9, 217, 1, ACCENT, controls);
    if (more) text(9, 229, 1, ACCENT, more);
}

static void status(enum Screen screen)
{
    TestResult item = diagnostics.results[screen];
    line(9, 40, state_color(item.state), "%s", diagnostics_state_name(item.state));
    if (item.code && item.description) line(9, 52, MUTED, "%03lX %s", (unsigned long)item.code, item.description);
}

static void menu_view(void)
{
    chrome("HARDWARE DIAGNOSTICS");
    for (unsigned i = DISPLAY; i <= RUN_ALL; ++i) {
        int y = 39 + (int)i * 20;
        if (i == (unsigned)diagnostics.selected) rect(5, y - 4, 310, 17, PANEL);
        text(10, y, 1, i == (unsigned)diagnostics.selected ? ACCENT : WHITE, labels[i]);
        if (i < COMPONENT_COUNT) {
            TestState state = diagnostics.results[i].state;
            text(157, y, 1, state_color(state), diagnostics_state_name(state));
        }
    }
    if (diagnostics.selected < COMPONENT_COUNT) {
        TestResult item = diagnostics.results[diagnostics.selected];
        if (item.code && item.description) {
            line(9, 198, state_color(item.state), "%03lX %s", (unsigned long)item.code, item.description);
        }
    }
    footer("UP/DOWN MOVE   A OPEN   START RUN ALL", "SELECT RESET RESULTS");
}

static void border(uint16_t color)
{
    rect(0, 0, TFT_WIDTH, 1, color);
    rect(0, TFT_HEIGHT - 1, TFT_WIDTH, 1, color);
    rect(0, 0, 1, TFT_HEIGHT, color);
    rect(TFT_WIDTH - 1, 0, 1, TFT_HEIGHT, color);
}

static void display_pattern(void)
{
    static const uint16_t solid[] = { RED, GREEN, BLUE, WHITE, BLACK };
    unsigned pattern = diagnostics.pattern;
    if (pattern < sizeof(solid) / sizeof(solid[0])) {
        clear(solid[pattern]);
    } else if (pattern == 5U) {
        static const uint16_t bars[] = { WHITE, YELLOW, CYAN, GREEN, MAGENTA, RED, BLUE, BLACK };
        static const char *const names[] = { "W", "Y", "C", "G", "M", "R", "B", "K" };
        for (unsigned i = 0; i < 8U; ++i) {
            rect((int)(40U * i), 0, 40, TFT_HEIGHT, bars[i]);
            text(13 + (int)(40U * i), 110, 2, (i < 4U || i == 5U) ? BLACK : WHITE, names[i]);
        }
    } else if (pattern == 6U) {
        for (int y = 0; y < TFT_HEIGHT; y += 16) {
            for (int x = 0; x < TFT_WIDTH; x += 16) rect(x, y, 16, 16, ((x + y) & 16) ? WHITE : BLACK);
        }
    } else if (pattern == 7U) {
        clear(BLACK);
        text(20, 16, 2, CYAN, "TOP");
        text(85, 16, 2, WHITE, "320 X 240");
        text(26, 95, 3, GREEN, "ST7789V RGB565");
        text(14, 209, 2, RED, "LEFT");
        text(247, 209, 2, BLUE, "RIGHT");
    } else {
        clear(BLACK);
        border(WHITE);
        rect(1, 1, 12, 12, RED);
        rect(307, 1, 12, 12, GREEN);
        rect(1, 227, 12, 12, BLUE);
        rect(307, 227, 12, 12, YELLOW);
        text(92, 107, 2, WHITE, "1 PX BORDER");
    }
}

static void display_view(void)
{
    status(DISPLAY);
    text(9, 76, 1, WHITE, "CHECK ALL 9 SCREENS VISUALLY.");
    text(9, 92, 1, WHITE, "320X240 LANDSCAPE / RGB565.");
    text(9, 108, 1, WHITE, "VERIFY RGB ORDER, TEXT, CORNERS AND BORDER.");
    line(9, 132, MUTED, "SPI1 %lu HZ / WRITE ONLY", (unsigned long)display_spi_hz);
    footer("A PASS   L FAIL   SELECT REPEAT   B BACK", NULL);
}

static void buttons_view(void)
{
    status(BUTTONS);
    line(9, 58, ACCENT, "%u/10 PRESS AND RELEASE", buttons_completed(&buttons));
    text(9, 73, 1, MUTED, "KEY      GPIO    STATE       COUNT     SEEN DONE");
    for (unsigned i = 0; i < BUTTON_COUNT; ++i) {
        unsigned bit = BUTTON_BIT(i);
        int y = 85 + (int)i * 12;
        bool held = (buttons.held & bit) != 0;
        if (held) rect(5, y - 2, 310, 11, GREEN);
        line(9, y, held ? BLACK : WHITE, "%-8s %-7s %-11s %-9u %-4s %s",
             button_names[i], button_pins[i], held ? "PRESSED" : "RELEASED", (unsigned)buttons.count[i],
             (buttons.seen_press & bit) ? "YES" : "-",
             (buttons.completed & bit) ? "YES" : "-");
    }
    footer(buttons_completed(&buttons) == BUTTON_COUNT ? "A CONTINUE   B BACK" : "TAP ALL KEYS   HOLD B/SELECT 1.5S TO END", NULL);
}

static void rgb_view(void)
{
    static const uint16_t swatches[] = { RED, GREEN, BLUE, YELLOW, CYAN, MAGENTA, WHITE, BLACK };
    status(RGB_LED);
    rect(190, 70, 115, 89, WHITE);
    rect(191, 71, 113, 87, swatches[diagnostics.rgb_color]);
    text(9, 70, 2, WHITE, rgb_names[diagnostics.rgb_color]);
    unsigned levels = rgb_levels();
    line(9, 96, MUTED, "PE7 RED   %u", levels & 1U);
    line(9, 110, MUTED, "PE8 GREEN %u", (levels >> 1U) & 1U);
    line(9, 124, MUTED, "PE9 BLUE  %u", (levels >> 2U) & 1U);
    for (unsigned i = 0; i < RGB_COUNT; ++i) {
        unsigned bit = 1U << i;
        uint16_t color = (diagnostics.rgb_confirmed & bit) ? GREEN : (diagnostics.rgb_failed & bit) ? RED : MUTED;
        rect(9 + (int)i * 38, 176, 30, 11, color);
    }
    footer("LEFT/RIGHT COLOR   A MATCH   L MISMATCH", "B BACK");
}

static void audio_view(void)
{
    status(AUDIO);
    text(9, 72, 2, WHITE, audio_names[diagnostics.tone]);
    line(9, 97, WHITE, "DAC %s   SAMPLE RATE %lu HZ",
         audio_error ? "ERROR" : audio_playing ? "PLAYING" : "MIDPOINT", (unsigned long)audio_sample_rate);
    line(9, 113, WHITE, "OUTPUT %u HZ   DIGITAL VOLUME %u%%", audio_frequency, audio_volume);
    text(9, 129, 1, MUTED, "B103 POT: ANALOG VOLUME");
    for (unsigned i = 0; i < TONE_COUNT; ++i) {
        line(9 + (int)(i % 2U) * 151, 155 + (int)(i / 2U) * 17,
             (diagnostics.audio_completed & (1U << i)) ? GREEN : MUTED,
             "%s", audio_names[i]);
    }
    footer("UP/DOWN TONE  A PLAY  B STOP/BACK  L FAIL", "LEFT/RIGHT VOLUME   START CONFIRM ALL");
}

static void battery_view(void)
{
    status(BATTERY);
    line(9, 78, WHITE, "RAW ADC1 (16 BIT)  %lu", (unsigned long)battery_reading.raw);
    line(9, 96, WHITE, "VREF+ FROM ADC3    %lu MV", (unsigned long)battery_reading.reference_mv);
    line(9, 114, WHITE, "PA0 INPUT         %lu MV", (unsigned long)battery_reading.input_mv);
    line(9, 132, WHITE, "CELL VOLTAGE      %lu MV", (unsigned long)battery_reading.battery_mv);
    if (battery_reading.state == PASS) {
        line(9, 150, ACCENT, "ESTIMATED CHARGE   %u%%", battery_reading.percent);
        const char *condition = battery_reading.battery_mv < 3500U ? "LOW" :
                                battery_reading.battery_mv >= 4150U ? "NEAR FULL" : "NORMAL";
        line(9, 168, WHITE, "CELL STATE         %s", condition);
    }
    else text(9, 150, 1, MUTED, "ESTIMATED CHARGE   --");
    footer("A CONTINUE   B BACK", NULL);
}

static void sd_view(void)
{
    status(MICROSD);
    if (diagnostics.sd_write_prompt) {
        text(9, 77, 2, WHITE, "RUN WRITE TEST?");
        text(9, 104, 1, WHITE, "CREATE, VERIFY AND DELETE ONE TEMP FILE.");
        text(9, 124, 1, YELLOW, "KEEP THE CARD INSERTED UNTIL COMPLETE.");
        footer("A CONFIRM WRITE   B CANCEL", NULL);
        return;
    }
    if (sd_result.capacity_mib) {
        line(9, 67, WHITE, "%lu MIB  %s  RCA %04X  %02X %s", (unsigned long)sd_result.capacity_mib,
             sd_result.card_type ? "SDHC/XC" : "SDSC", (unsigned)sd_result.rca, sd_result.manufacturer, sd_result.product);
        line(9, 80, WHITE, "%s  SEQUENTIAL READ %lu KIB/S",
             sd_result.mounted ? "FAT32 / 4-BIT" : "UNMOUNTED", (unsigned long)sd_result.read_kib_s);
    }
    if (sd_result.error) line(9, 94, MUTED, "DETAIL %08lX", (unsigned long)sd_result.detail);
    if (sd_result.mounted && !sd_result.writing) {
        line(9, 94, ACCENT, "ROOT / PAGE %u   %s", sd_result.page + 1U, sd_result.more ? "MORE" : "");
        for (unsigned i = 0; i < sd_result.entries; ++i) text(9, 107 + (int)i * 12, 1, WHITE, sd_result.names[i]);
        if (!sd_result.entries && !sd_busy()) text(9, 107, 1, MUTED, "EMPTY");
    }
    line(9, 181, state_color(sd_result.write_state), "WRITE  %s", diagnostics_state_name(sd_result.write_state));
    if (sd_result.stranded_file) line(9, 195, YELLOW, "CHECK LEFTOVER %s", sd_result.temp_name);
    else if (sd_result.write_error)
        line(9, 195, MUTED, "WRITE %03lX DETAIL %08lX", (unsigned long)sd_result.write_error, (unsigned long)sd_result.write_detail);
    footer("UP/DOWN PAGE   A WRITE TEST   B BACK",
           diagnostics.all ? "START CONTINUE   SELECT RETRY" : "SELECT RETRY");
}

static const char *init_state(bool ok) { return ok ? "READY" : "ERROR"; }

static void system_view(void)
{
    extern char _flash_used, _ram_d1_free;
    text(9, 41, 1, WHITE, "STM32H750VBT6 / CORTEX-M7");
    line(9, 54, ACCENT, "FW %s", FW_VERSION);
    line(9, 66, WHITE, "CPU %lu MHZ / AHB %lu MHZ", (unsigned long)(SystemCoreClock / 1000000U),
         (unsigned long)(HAL_RCC_GetHCLKFreq() / 1000000U));
    line(9, 79, WHITE, "APB1 %lu  APB2 %lu  APB3 %lu  APB4 %lu MHZ",
         (unsigned long)(HAL_RCC_GetPCLK1Freq() / 1000000U), (unsigned long)(HAL_RCC_GetPCLK2Freq() / 1000000U),
         (unsigned long)(HAL_RCCEx_GetD1PCLK1Freq() / 1000000U), (unsigned long)(HAL_RCCEx_GetD3PCLK1Freq() / 1000000U));
    line(9, 92, WHITE, "SPI1 %lu HZ / CLOCK %s", (unsigned long)display_spi_hz, init_state(diagnostics.clocks_ok));
    line(9, 105, WHITE, "FLASH %lu/128 KIB USED", (unsigned long)(((uintptr_t)&_flash_used + 1023U) / 1024U));
    line(9, 118, WHITE, "AXI SRAM %lu/512 KIB FREE", (unsigned long)((uintptr_t)&_ram_d1_free / 1024U));
    line(9, 131, WHITE, "ID %03lX REV %04lX", (unsigned long)HAL_GetDEVID(), (unsigned long)HAL_GetREVID());
    line(9, 144, WHITE, "UID %08lX %08lX %08lX", (unsigned long)HAL_GetUIDw2(),
         (unsigned long)HAL_GetUIDw1(), (unsigned long)HAL_GetUIDw0());
    line(9, 157, WHITE, "RESET %s (%08lX)", board_reset_reason(), (unsigned long)board_reset_flags);
    line(9, 170, WHITE, "UPTIME %lu S   DEBUG %03lX", (unsigned long)diagnostics.uptime_seconds, (unsigned long)board_debug_code);
    line(9, 185, MUTED, "LCD %s / BUTTONS READY / RGB READY", init_state(display_ready()));
    line(9, 198, MUTED, "DAC %s / ADC %s / SDMMC %s",
         init_state(diagnostics.audio_initialized && !audio_error), init_state(diagnostics.battery_initialized),
         init_state(sd_ready_to_probe()));
    footer("B BACK", NULL);
}

void ui_render(void)
{
    if (diagnostics.showing_pattern) {
        display_pattern();
        return;
    }
    if (diagnostics.screen == MENU) {
        menu_view();
        return;
    }
    chrome(labels[diagnostics.screen]);
    switch (diagnostics.screen) {
    case DISPLAY: display_view(); break;
    case BUTTONS: buttons_view(); break;
    case RGB_LED: rgb_view(); break;
    case AUDIO: audio_view(); break;
    case BATTERY: battery_view(); break;
    case MICROSD: sd_view(); break;
    case SYSTEM_INFO: system_view(); break;
    default: break;
    }
}
