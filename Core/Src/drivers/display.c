#include "drivers/display.h"
#include "diagnostic_logic.h"
#include "board.h"
#include <string.h>

#define STRIP_HEIGHT 4U
_Static_assert((TFT_ROTATION & 0x20) != 0 && (TFT_ROTATION & ~0xE0) == 0, "MADCTL must specify landscape");

uint16_t display_canvas[TFT_HEIGHT][TFT_WIDTH];
static uint16_t sent[TFT_HEIGHT][TFT_WIDTH];
static uint8_t pixels[TFT_WIDTH * STRIP_HEIGHT * 2];
static SPI_HandleTypeDef spi = { .Instance = SPI1 };
static unsigned row;
static bool force_frame;
static uint32_t deadline;
static enum { RESET_LOW, RESET_HIGH, SLEEP_OUT, READY, BROKEN } phase;
uint32_t display_error, display_spi_hz;

static bool send_bytes(bool data, const uint8_t *bytes, uint16_t length)
{
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_1, data ? GPIO_PIN_SET : GPIO_PIN_RESET);
    if (HAL_SPI_Transmit(&spi, bytes, length, 8U) == HAL_OK) return true;
    display_error = 0x102U;
    phase = BROKEN;
    return false;
}

static bool command(uint8_t cmd, const uint8_t *params, uint16_t count)
{
    return send_bytes(false, &cmd, 1) && (!count || send_bytes(true, params, count));
}

void display_init(uint32_t now)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_SPI1_CLK_ENABLE();

    GPIO_InitTypeDef gpio = {
        .Pin = GPIO_PIN_5 | GPIO_PIN_7, .Mode = GPIO_MODE_AF_PP,
        .Speed = GPIO_SPEED_FREQ_HIGH, .Alternate = GPIO_AF5_SPI1, .Pull = GPIO_PULLDOWN,
    };
    HAL_GPIO_Init(GPIOA, &gpio);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0 | GPIO_PIN_1, GPIO_PIN_RESET);
    gpio = (GPIO_InitTypeDef) { .Pin = GPIO_PIN_0 | GPIO_PIN_1, .Mode = GPIO_MODE_OUTPUT_PP };
    HAL_GPIO_Init(GPIOB, &gpio);

    uint32_t kernel = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SPI1);
    if (!kernel) {
        __HAL_RCC_SPI123_CONFIG(RCC_SPI123CLKSOURCE_CLKP);
        kernel = HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SPI1);
    }
    display_spi_hz = kernel / 16U;
    spi.Init = (SPI_InitTypeDef) {
        .Mode = SPI_MODE_MASTER, .Direction = SPI_DIRECTION_2LINES_TXONLY,
        .DataSize = SPI_DATASIZE_8BIT, .CLKPolarity = SPI_POLARITY_LOW,
        .CLKPhase = SPI_PHASE_1EDGE, .NSS = SPI_NSS_SOFT,
        .BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16,
        .FirstBit = SPI_FIRSTBIT_MSB, .FifoThreshold = SPI_FIFO_THRESHOLD_01DATA,
        .MasterKeepIOState = SPI_MASTER_KEEP_IO_STATE_ENABLE,
    };
    if (!display_spi_hz || display_spi_hz > 12500000U || HAL_SPI_Init(&spi) != HAL_OK) {
        display_error = 0x101U;
        phase = BROKEN;
        return;
    }
    deadline = now + 20U;
    row = TFT_HEIGHT;
}

static void send_strip(void)
{
    while (row < TFT_HEIGHT && !force_frame &&
           memcmp(display_canvas[row], sent[row], sizeof(sent[row])) == 0) ++row;
    if (row == TFT_HEIGHT) {
        force_frame = false;
        return;
    }

    unsigned end = row + STRIP_HEIGHT;
    if (end > TFT_HEIGHT) end = TFT_HEIGHT;
    /* The 320x240 landscape image occupies the full addressable GRAM. */
    const uint16_t last_column = TFT_WIDTH - 1U;
    const uint16_t last_row = end - 1U;
    uint8_t columns[] = { 0, 0, last_column >> 8, last_column & 255U };
    uint8_t rows[] = { row >> 8, row & 255U, last_row >> 8, last_row & 255U };
    unsigned index = 0;
    for (unsigned y = row; y < end; ++y) {
        for (unsigned x = 0; x < TFT_WIDTH; ++x) {
            uint16_t value = display_canvas[y][x];
            pixels[index++] = (uint8_t)(value >> 8);
            pixels[index++] = (uint8_t)value;
        }
    }
    if (command(0x2A, columns, sizeof(columns)) && command(0x2B, rows, sizeof(rows)) &&
        command(0x2C, NULL, 0) && send_bytes(true, pixels, (uint16_t)index)) {
        for (; row < end; ++row) memcpy(sent[row], display_canvas[row], sizeof(sent[row]));
        if (row == TFT_HEIGHT) force_frame = false;
    }
}

void display_update(uint32_t now)
{
    if (!tick_due(now, deadline)) return;
    switch (phase) {
    case RESET_LOW:
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_SET);
        phase = RESET_HIGH;
        deadline = now + 150U;
        break;
    case RESET_HIGH:
        if (command(0x11, NULL, 0)) {
            phase = SLEEP_OUT;
            deadline = now + 120U;
        }
        break;
    case SLEEP_OUT: {
        uint8_t format = 0x55U;
        uint8_t madctl = TFT_ROTATION | (TFT_BGR ? 0x08U : 0U);
        if (command(0x3A, &format, 1) && command(0x36, &madctl, 1) &&
            command(TFT_INVERT ? 0x21 : 0x20, NULL, 0) && command(0x13, NULL, 0) &&
            command(0x29, NULL, 0)) {
            phase = READY;
            force_frame = true;
            row = 0;
        }
        break;
    }
    case READY:
        send_strip();
        break;
    case BROKEN:
        break;
    }
}

bool display_ready(void) { return phase == READY; }
bool display_frame_sent(void) { return display_ready() && row == TFT_HEIGHT; }
void display_present(void) { row = 0; }
