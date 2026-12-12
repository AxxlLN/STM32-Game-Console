#include "spi.h"

/* ST7789V Fig. 16 and ILI9341 §7.1.10 use serial dummy clocks.
   ILI9341 D3 is documented separately in §8.3.23 as a dummy read period. */
const DisplayReadCommand cs_read_commands[DISPLAY_ILI_COMMANDS] = {
    {0x04, 1, 3}, {0x09, 1, 4}, {0x0a, 0, 1}, {0x0b, 0, 1}, {0x0c, 0, 1},
    {0xda, 0, 1}, {0xdb, 0, 1}, {0xdc, 0, 1}, {0xd3, 8, 3}
};

void cs_begin(void)
{
    cs_pin_sda_output(true);
    cs_pin_select(true);
    cs_half_period(); /* CS setup. SCK already low. */
    cs_transaction_started();
}

void cs_end(void)
{
    cs_half_period(); /* CS hold after the final falling SCK edge. */
    cs_pin_select(false);
    cs_half_period(); /* Minimum CS high time and LCD output release. */
}

static void send_byte(uint8_t byte, bool release)
{
    for (unsigned bit = 0x80U; bit; bit >>= 1) {
        cs_pin_sda((byte & bit) != 0U);
        cs_half_period();
        cs_pin_clock(true);
        cs_half_period();
        if (release && bit == 1U) cs_pin_sda_output(false);
        cs_pin_clock(false);
    }
}

void cs_write(bool data, const uint8_t *bytes, unsigned count)
{
    cs_pin_dc(data);
    for (unsigned i = 0; i < count; ++i) send_byte(bytes[i], false);
    cs_tx_count(count);
}

void cs_write_register(uint8_t command, const uint8_t *data, unsigned count)
{
    cs_begin();
    cs_write(false, &command, 1);
    if (count) cs_write(true, data, count);
    cs_end();
}

static uint8_t receive_bit(void)
{
    cs_half_period();
    cs_pin_clock(true);
    uint8_t pins = cs_pin_input();
    cs_half_period();
    cs_pin_clock(false);
    return pins;
}

static void receive(unsigned bits, volatile uint8_t *sdo_out, volatile uint8_t *sda_out)
{
    uint8_t sdo = 0, sda = 0;
    for (unsigned i = 0; i < bits; ++i) {
        uint8_t pins = receive_bit();
        sdo = (sdo << 1) | (pins & 1U);
        sda = (sda << 1) | ((pins >> 1) & 1U);
    }
    *sdo_out = sdo;
    *sda_out = sda;
}

void cs_read_register(const DisplayReadCommand *cmd, bool trailing_clock,
                      volatile DisplayCsSample *sample)
{
    cs_pin_sda_output(false);
    cs_half_period();
    sample->idle = cs_pin_input();
    cs_begin();
    cs_pin_dc(false);
    send_byte(cmd->command, true);
    cs_tx_count(1);
    cs_pin_dc(true); /* Don't-care for serial readback. Hold data phase for unknown opcodes. */
    if (cmd->dummy_bits) receive(cmd->dummy_bits, &sample->dummy_sdo, &sample->dummy_sda);
    else sample->dummy_sdo = sample->dummy_sda = 0xffU;
    for (unsigned i = 0; i < 4; ++i) {
        if (i < cmd->bytes) receive(8, &sample->sdo[i], &sample->sda[i]);
        else sample->sdo[i] = sample->sda[i] = 0;
    }
    sample->trailing = trailing_clock ? receive_bit() : 0xffU;
    cs_end();
    /* Leave SDA released until the next write or read, with CS high. */
}
