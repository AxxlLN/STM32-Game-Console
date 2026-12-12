#include "spi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (0)

static bool selected, clock_high, dc, sda, output, read_transaction;
static unsigned ticks, last_cs, last_edge, last_dc, last_sda;
static unsigned starts, deselects, tx_count, edges, received, tx_bits;
static uint8_t captured[4], captured_dc[4], rx[40];

static _Noreturn void fail(const char *expr, unsigned line)
{
    fprintf(stderr, "line %u: %s\n", line, expr);
    exit(EXIT_FAILURE);
}

void cs_half_period(void) { ++ticks; }

void cs_pin_select(bool value)
{
    CHECK(value != selected && !clock_high && ticks > last_cs);
    CHECK(ticks > last_edge);
    if (!value) {
        CHECK(output != read_transaction);
        ++deselects;
    }
    selected = value;
    last_cs = ticks;
}

void cs_pin_clock(bool high)
{
    CHECK(selected && clock_high != high && ticks > last_edge && ticks > last_cs);
    if (high) {
        CHECK(ticks > last_dc && ticks > last_sda);
        if (output) {
            CHECK(!read_transaction || tx_bits < 8);
            CHECK(tx_bits < sizeof(captured) * 8);
            unsigned index = tx_bits / 8;
            captured[index] = captured[index] * 2 + sda;
            captured_dc[index] = captured_dc[index] * 2 + dc;
            ++tx_bits;
        }
        ++edges;
    }
    if (!high && read_transaction && edges == 8) CHECK(!output);
    clock_high = high;
    last_edge = ticks;
}

void cs_pin_dc(bool value)
{
    CHECK(!clock_high);
    dc = value;
    last_dc = ticks;
}

void cs_pin_sda(bool value)
{
    CHECK(output && !clock_high);
    sda = value;
    last_sda = ticks;
}

void cs_pin_sda_output(bool value)
{
    if (selected) CHECK(!value && clock_high && tx_bits == 8 && ticks > last_edge);
    output = value;
}

uint8_t cs_pin_input(void)
{
    CHECK(!output);
    if (!selected) return 3;
    CHECK(clock_high && dc && received < sizeof(rx));
    return rx[received++];
}

void cs_transaction_started(void) { ++starts; }
void cs_tx_count(unsigned count) { tx_count += count; }

static void begin_case(bool read)
{
    CHECK(!selected && !clock_high && starts == deselects);
    read_transaction = read;
    ticks += 2;
    edges = tx_bits = received = 0;
    memset(captured, 0, sizeof(captured));
    memset(captured_dc, 0, sizeof(captured_dc));
}

static void check_read(unsigned index, bool trailing, unsigned dummy_bits, unsigned bytes)
{
    begin_case(true);
    DisplayCsSample sample;
    unsigned result_bits = dummy_bits + bytes * 8U;
    for (unsigned i = 0; i < result_bits + trailing; ++i) rx[i] = (i % 2) ? 1 : 2;
    unsigned initial_starts = starts, initial_tx = tx_count;
    const DisplayReadCommand *cmd = &cs_read_commands[index];
    CHECK(cmd->dummy_bits == dummy_bits && cmd->bytes == bytes);
    cs_read_register(cmd, trailing, &sample);
    CHECK(starts == initial_starts + 1 && deselects == starts && tx_count == initial_tx + 1);
    CHECK(edges == 8 + result_bits + trailing && received == result_bits + trailing);
    CHECK(captured[0] == cmd->command && captured_dc[0] == 0 && sample.idle == 3);
    CHECK(tx_bits == 8 && !output);
    CHECK(sample.trailing == (trailing ? rx[result_bits] : 255));
    unsigned expected_dummy = dummy_bits == 1 ? 0 : dummy_bits == 8 ? 0x55 : 255;
    CHECK(sample.dummy_sdo == expected_dummy);
    CHECK(sample.dummy_sda == (dummy_bits == 1 ? 1 : dummy_bits == 8 ? 0xAA : 255));
    for (unsigned i = 0; i < bytes; ++i) {
        CHECK(sample.sdo[i] == (dummy_bits == 1 ? 0xAA : 0x55));
        CHECK(sample.sda[i] == (dummy_bits == 1 ? 0x55 : 0xAA));
    }
    for (unsigned i = bytes; i < 4; ++i) CHECK(sample.sdo[i] == 0 && sample.sda[i] == 0);
}

int main(void)
{
    begin_case(false);
    const uint8_t args[] = {0x00, 0xef};
    cs_write_register(0x2a, args, sizeof(args));
    CHECK(starts == 1 && deselects == 1 && tx_count == 3 && edges == 24);
    CHECK(captured[0] == 0x2a && captured[1] == 0 && captured[2] == 0xef);
    CHECK(captured_dc[0] == 0 && captured_dc[1] == 0xff && captured_dc[2] == 0xff);

    check_read(0, true, 1, 3);   /* ST7789V RDDID */
    check_read(1, false, 1, 4);  /* ILI9341 RDDST */
    check_read(2, true, 0, 1);   /* ST7789V RDDPM */
    check_read(8, false, 8, 3);  /* ILI9341 RDID4 */
    begin_case(false);
    cs_write_register(0x11, NULL, 0); /* SDA becomes an output while CS is high. */
    CHECK(captured[0] == 0x11 && edges == 8 && starts == deselects);
    return 0;
}
