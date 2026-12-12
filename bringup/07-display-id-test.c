#include "platform.h"
#include <stddef.h>

#define SCK (1U << 5)
#define SDO (1U << 6)
#define SDA (1U << 7)
#define RESET (1U << 0)
#define DC (1U << 1)
#define TICK_CYCLES (HSI_HZ / 1000U)
#define HALF_SCK_CYCLES (HSI_HZ / 150000U) /* About 75 kHz before software overhead. */
#define PHASE_COUNT 3U
#define PULL_COUNT 2U
#define REPEAT_COUNT 2U

typedef struct {
    uint8_t opcode, dummy_bits, reply_bytes;
} ReadCommand;

/* ST7789V serial timing in Figure 16 overrides the parallel dummy reads in §9.1. */
static const ReadCommand read_commands[] = {
    {0x04, 1, 3}, {0x09, 1, 4},
    {0x0a, 0, 1}, {0x0b, 0, 1}, {0x0c, 0, 1},
    {0x0d, 0, 1}, {0x0e, 0, 1}, {0x0f, 0, 1},
    {0xda, 0, 1}, {0xdb, 0, 1}, {0xdc, 0, 1}
};

#define COMMAND_COUNT (sizeof(read_commands) / sizeof(read_commands[0]))
#define SAMPLE_COUNT (PHASE_COUNT * PULL_COUNT * REPEAT_COUNT * COMMAND_COUNT)

typedef struct {
    uint8_t sdo[4], sda[4];
    uint8_t dummy_levels, idle_levels, trailing_levels, reserved;
} DisplayIdSample;

typedef struct {
    uint32_t magic, version, flags, state;
    uint32_t completed_samples, total_samples, current_index, sample_size;
    DisplayIdSample samples[SAMPLE_COUNT];
} DisplayIdDiagnostics;

_Static_assert(sizeof(DisplayIdSample) == 12U &&
               offsetof(DisplayIdDiagnostics, samples) == 32U &&
               sizeof(DisplayIdDiagnostics) == 1616U, "SWD record layout");
volatile DisplayIdDiagnostics bringup_display_id;

static void half_period(void)
{
    uint32_t start = SysTick->VAL;
    for (;;) {
        uint32_t now = SysTick->VAL;
        uint32_t elapsed = start >= now ? start - now : start + TICK_CYCLES - now;
        if (elapsed >= HALF_SCK_CYCLES) return;
    }
}

static void tx_byte(uint8_t byte, bool release_sda)
{
    for (unsigned mask = 0x80U; mask; mask >>= 1U) {
        GPIOA->BSRR = byte & mask ? SDA : SDA << 16;
        half_period();
        GPIOA->BSRR = SCK;
        half_period();
        if (release_sda && mask == 1U) {
            /* Hold the final input bit after its rising edge, then release before falling. */
            GPIOA->MODER &= ~(3U << (7U * 2U));
            __DSB();
        }
        GPIOA->BSRR = SCK << 16;
    }
}

static uint8_t levels(void)
{
    return (GPIOA->IDR & (SDO | SDA)) >> 6;
}

static uint8_t rx_clock(void)
{
    /* The LCD changes its output at the falling edge. Sample just after the next rise. */
    half_period();
    GPIOA->BSRR = SCK;
    __DSB();
    uint8_t bits = levels();
    half_period();
    GPIOA->BSRR = SCK << 16;
    return bits;
}

static void write_register(uint8_t cmd, uint8_t value)
{
    GPIOB->BSRR = DC << 16;
    tx_byte(cmd, false);
    GPIOB->BSRR = DC;
    tx_byte(value, false);
}

static void take_sample(const ReadCommand *cmd, unsigned phase, unsigned pull,
                        volatile DisplayIdSample *result)
{
    /* The fixed-low CS cannot close a read. Before the next attempt reset the LCD,
       keeping SDA undriven until the LCD has had time to leave its read state. */
    GPIOB->BSRR = (RESET | DC) << 16;
    bringup_gpio_mode(GPIOA, 6, 0, pull);
    bringup_gpio_mode(GPIOA, 7, 0, pull);
    bringup_delay(20);
    GPIOB->BSRR = RESET;
    bringup_delay(150);
    result->idle_levels = levels();
    GPIOA->BSRR = SDA << 16;
    bringup_gpio_mode(GPIOA, 7, 1, pull);

    if (phase >= 1) {
        tx_byte(0x11, false); /* SLPOUT */
        bringup_delay(150);
    }
    if (phase == 2) {
        write_register(0x3a, 0x55);
        write_register(0x36, 0x08); /* BGR makes the readback distinct from reset 0x00. */
    }

    GPIOB->BSRR = DC << 16;
    tx_byte(cmd->opcode, true);
    /* D/CX is sampled on the final command rise. It is don't-care during readback. */
    result->dummy_levels = cmd->dummy_bits ? rx_clock() : 0xffU;
    for (unsigned i = 0; i < cmd->reply_bytes; ++i) {
        uint8_t sdo = 0, sda = 0;
        for (unsigned bit = 0; bit < 8U; ++bit) {
            uint8_t sampled = rx_clock();
            sdo = (sdo << 1) | (sampled & 1U);
            sda = (sda << 1) | (sampled >> 1);
        }
        result->sdo[i] = sdo;
        result->sda[i] = sda;
    }
    /* Figure 16 shows one clock after D0 before the transaction stop. */
    result->trailing_levels = rx_clock();
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOAEN | RCC_AHB4ENR_GPIOBEN;
    (void)RCC->AHB4ENR;
    GPIOA->BSRR = (SCK | SDA) << 16;
    GPIOB->BSRR = (RESET | DC) << 16;
    GPIOA->OTYPER &= ~(SCK | SDA);
    GPIOB->OTYPER &= ~(RESET | DC);
    MODIFY_REG(GPIOA->OSPEEDR, (3U << 10) | (3U << 14), (1U << 10) | (1U << 14));
    bringup_gpio_mode(GPIOA, 6, 0, 0);
    bringup_gpio_mode(GPIOA, 7, 0, 0);
    bringup_gpio_mode(GPIOA, 5, 1, 0);
    bringup_gpio_mode(GPIOB, 0, 1, 0);
    bringup_gpio_mode(GPIOB, 1, 1, 0);

    bringup_display_id.version = 1;
    bringup_display_id.flags = 7; /* Fixed CS low, sample SDA as well, reset before each read. */
    bringup_display_id.state = 1;
    bringup_display_id.current_index = UINT32_MAX;
    bringup_display_id.total_samples = SAMPLE_COUNT;
    bringup_display_id.sample_size = sizeof(DisplayIdSample);
    bringup_display_id.magic = 0x4c494431U; /* LID1 */
    bringup_stage(1);

    unsigned index = 0;
    for (unsigned phase = 0; phase < PHASE_COUNT; ++phase) {
        bringup_stage(phase + 2);
        for (unsigned pull = 1; pull <= PULL_COUNT; ++pull) {
            for (unsigned repeat = 0; repeat < REPEAT_COUNT; ++repeat) {
                for (unsigned i = 0; i < COMMAND_COUNT; ++i) {
                    bringup_display_id.current_index = index;
                    take_sample(&read_commands[i], phase, pull, &bringup_display_id.samples[index]);
                    __DMB();
                    bringup_display_id.completed_samples = ++index;
                }
            }
        }
    }
    bringup_display_id.current_index = UINT32_MAX;
    bringup_display_id.state = 2;
    bringup_stage(5);
    for (;;) {
        bringup_led_set(true);
        bringup_delay(100);
        bringup_led_set(false);
        bringup_delay(1900);
    }
}
