#ifndef BRINGUP_DISPLAY_CS_SPI_H
#define BRINGUP_DISPLAY_CS_SPI_H

#include <stdbool.h>
#include <stdint.h>

enum DisplayController { DISPLAY_NONE, DISPLAY_ST7789V, DISPLAY_ILI9341 };
enum { DISPLAY_PHASES = 2, DISPLAY_PULLS = 3, DISPLAY_REPEATS = 2 };
enum { DISPLAY_ST_COMMANDS = 8, DISPLAY_ILI_COMMANDS = 9 };
enum { DISPLAY_SAMPLES = DISPLAY_PHASES * DISPLAY_PULLS * DISPLAY_REPEATS *
                         (DISPLAY_ST_COMMANDS + DISPLAY_ILI_COMMANDS) };

typedef struct {
    uint8_t command, dummy_bits, bytes;
} DisplayReadCommand;

typedef struct {
    uint8_t sdo[4], sda[4];
    uint8_t dummy_sdo, dummy_sda, trailing, idle;
} DisplayCsSample;

extern const DisplayReadCommand cs_read_commands[DISPLAY_ILI_COMMANDS];

void cs_pin_select(bool selected);
void cs_pin_clock(bool high);
void cs_pin_dc(bool data);
void cs_pin_sda(bool high);
void cs_pin_sda_output(bool output);
uint8_t cs_pin_input(void);
void cs_half_period(void);

void cs_transaction_started(void);
void cs_tx_count(unsigned count);

void cs_begin(void);
void cs_end(void);
void cs_write(bool data, const uint8_t *bytes, unsigned count);
void cs_write_register(uint8_t command, const uint8_t *data, unsigned count);
void cs_read_register(const DisplayReadCommand *cmd, bool trailing_clock,
                      volatile DisplayCsSample *sample);

#endif
