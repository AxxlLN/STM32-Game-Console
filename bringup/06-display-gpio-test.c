#include "platform.h"

#define SCK (1U << 5)
#define MOSI (1U << 7)
#define RESET (1U << 0)
#define DC (1U << 1)

typedef struct {
    uint32_t magic, version, current_stage, completed_cycles;
    uint32_t gpioa_moder, gpioa_odr, gpioa_idr;
    uint32_t gpiob_moder, gpiob_odr, gpiob_idr;
} DisplayGpioDiagnostics;

_Static_assert(sizeof(DisplayGpioDiagnostics) == 40U, "SWD record layout");
volatile DisplayGpioDiagnostics bringup_display_gpio;

static void set_outputs(uint32_t port_a, uint32_t port_b)
{
    GPIOA->BSRR = port_a | (((SCK | MOSI) & ~port_a) << 16);
    GPIOB->BSRR = port_b | (((RESET | DC) & ~port_b) << 16);
}

static void capture(void)
{
    bringup_display_gpio.gpioa_moder = GPIOA->MODER;
    bringup_display_gpio.gpioa_odr = GPIOA->ODR;
    bringup_display_gpio.gpioa_idr = GPIOA->IDR;
    bringup_display_gpio.gpiob_moder = GPIOB->MODER;
    bringup_display_gpio.gpiob_odr = GPIOB->ODR;
    bringup_display_gpio.gpiob_idr = GPIOB->IDR;
}

void bringup_main(void)
{
    static const uint8_t levels[][2] = {
        {0, 0}, {SCK, 0}, {MOSI, 0}, {0, RESET}, {0, DC}, {SCK | MOSI, RESET | DC}
    };

    bringup_platform_init();
    bringup_led_init();
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOAEN | RCC_AHB4ENR_GPIOBEN;
    (void)RCC->AHB4ENR;
    set_outputs(0, 0);
    GPIOA->OTYPER &= ~(SCK | MOSI);
    GPIOB->OTYPER &= ~(RESET | DC);
    bringup_gpio_mode(GPIOA, 5, 1, 0);
    bringup_gpio_mode(GPIOA, 7, 1, 0);
    bringup_gpio_mode(GPIOB, 0, 1, 0);
    bringup_gpio_mode(GPIOB, 1, 1, 0);
    bringup_display_gpio.version = 1;
    bringup_display_gpio.magic = 0x4c475049U; /* LGPI */

    for (;;) {
        for (unsigned i = 0; i < sizeof(levels) / sizeof(*levels); ++i) {
            bringup_display_gpio.current_stage = 0; /* PE3 preamble, retain previous outputs. */
            bringup_stage(i + 1);
            set_outputs(levels[i][0], levels[i][1]);
            bringup_delay(1); /* Let the pad settle before the first IDR sample. */
            capture();
            __DMB();
            bringup_display_gpio.current_stage = i + 1;
            uint32_t start = bringup_millis();
            uint32_t last = start;
            for (;;) {
                uint32_t now = bringup_millis();
                if (now - start >= 15000U) break;
                if (now - last >= 100U) {
                    capture();
                    last = now;
                }
            }
        }
        ++bringup_display_gpio.completed_cycles;
    }
}
