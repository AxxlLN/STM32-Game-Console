#include "platform.h"
#include <stddef.h>

#define LCD_RESET (1U << 0)
#define LCD_DC (1U << 1)
#define LCD_WIDTH 320U
#define LCD_HEIGHT 240U
#define STRIP_ROWS 4U
#define SPI_TIMEOUT_MS 50U
#define SPI_NSS_CONFIG SPI_CFG2_SSM
#define SPI_NSS_MODE_MASK (SPI_CFG2_SSM | SPI_CFG2_SSIOP | SPI_CFG2_SSOE | SPI_CFG2_MASTER)

enum SpiError {
    SPI_OK, SPI_CLOCK_CONFIG, SPI_PLL_LOCK, SPI_ENABLE, SPI_TSIZE,
    SPI_TXP_TIMEOUT, SPI_CSTART_TIMEOUT, SPI_EOT_TIMEOUT, SPI_MODE_FAULT, SPI_MASTER_CONFIG
};

enum SpiPhase {
    PHASE_CLOCK = 1, PHASE_SSI, PHASE_SOFT_NSS, PHASE_MASTER, PHASE_TSIZE,
    PHASE_ENABLE, PHASE_FIRST_TXP, PHASE_CSTART, PHASE_TXP, PHASE_EOT, PHASE_DISABLE
};

typedef struct {
    uint32_t reason, command, dc, frames_requested, frames_enqueued;
    uint32_t cr1, cr2, cfg1, cfg2, sr;
    uint32_t rcc_cr, spi123sel, pllckselr, pllcfgr, pll1divr, apb2enr;
    uint32_t phase;
} SpiFailure;

_Static_assert(offsetof(SpiFailure, phase) == 64U && sizeof(SpiFailure) == 68U,
               "Keep the original sixteen-word SPI diagnostic layout");

/* Captured on failure before modifying the peripheral. Read through SWD. */
volatile SpiFailure bringup_spi_failure;
static uint8_t last_command;
static bool transfer_dc;
static uint16_t requested, enqueued;
static enum SpiPhase phase;

static void spi_reset(void)
{
    RCC->APB2RSTR |= RCC_APB2RSTR_SPI1RST;
    (void)RCC->APB2RSTR;
    RCC->APB2RSTR &= ~RCC_APB2RSTR_SPI1RST;
    (void)RCC->APB2RSTR;
}

static void display_pins(void)
{
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOAEN | RCC_AHB4ENR_GPIOBEN;
    (void)RCC->AHB4ENR;
    GPIOB->BSRR = (LCD_RESET | LCD_DC) << 16;
    GPIOB->OTYPER &= ~(LCD_RESET | LCD_DC);
    bringup_gpio_mode(GPIOB, 0, 1, 0);
    bringup_gpio_mode(GPIOB, 1, 1, 0);
    /* AF5 only for PA5 and PA7. PA13/PA14 stay in their reset debug mux. */
    const unsigned sck_af = 5U * 4U, mosi_af = 7U * 4U;
    MODIFY_REG(GPIOA->AFR[0], (15U << sck_af) | (15U << mosi_af),
               (5U << sck_af) | (5U << mosi_af));
    GPIOA->OTYPER &= ~((1U << 5) | (1U << 7));
    MODIFY_REG(GPIOA->OSPEEDR, (3U << 10) | (3U << 14), (1U << 10) | (1U << 14));
    bringup_gpio_mode(GPIOA, 5, 2, 2);
    bringup_gpio_mode(GPIOA, 7, 2, 2);
}

static _Noreturn void display_fail(unsigned stage, enum SpiError reason)
{
    bringup_spi_failure.sr = SPI1->SR;
    bringup_spi_failure.cr1 = SPI1->CR1;
    bringup_spi_failure.cr2 = SPI1->CR2;
    bringup_spi_failure.cfg1 = SPI1->CFG1;
    bringup_spi_failure.cfg2 = SPI1->CFG2;
    bringup_spi_failure.rcc_cr = RCC->CR;
    bringup_spi_failure.spi123sel = RCC->D2CCIP1R & RCC_D2CCIP1R_SPI123SEL;
    bringup_spi_failure.pllckselr = RCC->PLLCKSELR;
    bringup_spi_failure.pllcfgr = RCC->PLLCFGR;
    bringup_spi_failure.pll1divr = RCC->PLL1DIVR;
    bringup_spi_failure.apb2enr = RCC->APB2ENR;
    bringup_spi_failure.command = last_command;
    bringup_spi_failure.dc = transfer_dc;
    bringup_spi_failure.frames_requested = requested;
    bringup_spi_failure.frames_enqueued = enqueued;
    bringup_spi_failure.phase = phase;
    bringup_spi_failure.reason = reason;
    bringup_fail(stage, bringup_spi_failure.sr);
}

static void spi_init(void)
{
    phase = PHASE_CLOCK;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;

    /*
     * Keep SPI123SEL on its reset source PLL1Q. RM0433 requires both
     * kernel clock sources to run during a mux switch, even after reset.
     * HSI / 10 * 60 / 6 = 64 MHz on PLL1Q; SYSCLK remains on HSI.
     */
    if ((RCC->D2CCIP1R & RCC_D2CCIP1R_SPI123SEL) != 0U) display_fail(2, SPI_CLOCK_CONFIG);
    MODIFY_REG(RCC->PLLCKSELR, RCC_PLLCKSELR_PLLSRC | RCC_PLLCKSELR_DIVM1,
               RCC_PLLCKSELR_PLLSRC_HSI | (10U << RCC_PLLCKSELR_DIVM1_Pos));
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLL1RGE | RCC_PLLCFGR_PLL1VCOSEL |
               RCC_PLLCFGR_PLL1FRACEN | RCC_PLLCFGR_DIVP1EN | RCC_PLLCFGR_DIVQ1EN | RCC_PLLCFGR_DIVR1EN,
               RCC_PLLCFGR_PLL1RGE_2 | RCC_PLLCFGR_DIVQ1EN);
    RCC->PLL1DIVR = (59U << RCC_PLL1DIVR_N1_Pos) | (1U << RCC_PLL1DIVR_P1_Pos) |
                   (5U << RCC_PLL1DIVR_Q1_Pos) | (1U << RCC_PLL1DIVR_R1_Pos);
    RCC->CR |= RCC_CR_PLL1ON;
    if (!bringup_wait(&RCC->CR, RCC_CR_PLL1RDY, RCC_CR_PLL1RDY, 20U)) display_fail(2, SPI_PLL_LOCK);
    spi_reset();

    /* 8-bit frames, one-byte FIFO threshold, PLL1Q / 64 = 1 MHz nominal. */
    MODIFY_REG(SPI1->CFG1, SPI_CFG1_DSIZE | SPI_CFG1_MBR,
               (7U << SPI_CFG1_DSIZE_Pos) | (5U << SPI_CFG1_MBR_Pos));

    /* After reset SSI is low. Drive inactive software NSS before entering master mode. */
    phase = PHASE_SSI;
    SPI1->CR1 = SPI_CR1_SSI;
    if ((SPI1->CR1 & (SPI_CR1_SSI | SPI_CR1_SPE)) != SPI_CR1_SSI)
        display_fail(2, SPI_ENABLE);

    phase = PHASE_SOFT_NSS;
    SPI1->CFG2 = SPI_NSS_CONFIG | SPI_CFG2_COMM_0; /* SSIOP=0, MASTER=0. */
    if (SPI1->SR & SPI_SR_MODF) display_fail(2, SPI_MODE_FAULT);
    if ((SPI1->CFG2 & SPI_NSS_MODE_MASK) != SPI_NSS_CONFIG)
        display_fail(2, SPI_MASTER_CONFIG);
    __DSB();

    phase = PHASE_MASTER;
    SPI1->CFG2 |= SPI_CFG2_MASTER | SPI_CFG2_AFCNTR;
    if (SPI1->SR & SPI_SR_MODF) display_fail(2, SPI_MODE_FAULT);
    if ((SPI1->CFG2 & SPI_NSS_MODE_MASK) != (SPI_NSS_CONFIG | SPI_CFG2_MASTER))
        display_fail(2, SPI_MASTER_CONFIG);
}

static enum SpiError wait_spi(uint32_t flag, uint32_t start, enum SpiError timeout)
{
    do {
        uint32_t status = SPI1->SR;
        if (status & SPI_SR_MODF) return SPI_MODE_FAULT;
        if ((status & flag) || (timeout == SPI_CSTART_TIMEOUT && (SPI1->CR1 & SPI_CR1_CSTART))) {
            return SPI_OK;
        }
    } while (bringup_millis() - start < SPI_TIMEOUT_MS);
    return timeout;
}

static uint8_t frame_byte(const uint8_t *bytes, uint16_t i, uint16_t color)
{
    return bytes ? bytes[i] : (uint8_t)((i & 1U) ? color : color >> 8);
}

static enum SpiError transfer(bool data, const uint8_t *bytes, uint16_t count, uint16_t color)
{
    transfer_dc = data;
    requested = count;
    enqueued = 0;
    GPIOB->BSRR = data ? LCD_DC : LCD_DC << 16;
    phase = PHASE_TSIZE;
    if (SPI1->SR & SPI_SR_MODF) return SPI_MODE_FAULT;
    if ((SPI1->CFG2 & SPI_NSS_MODE_MASK) != (SPI_NSS_CONFIG | SPI_CFG2_MASTER))
        return SPI_MASTER_CONFIG;
    if (!(SPI1->CR1 & SPI_CR1_SSI)) return SPI_ENABLE;
    if (!count || (SPI1->CR1 & SPI_CR1_SPE)) return SPI_TSIZE;
    SPI1->CR2 = (uint32_t)count << SPI_CR2_TSIZE_Pos;
    if ((SPI1->CR2 & SPI_CR2_TSIZE) != ((uint32_t)count << SPI_CR2_TSIZE_Pos)) return SPI_TSIZE;
    phase = PHASE_ENABLE;
    SPI1->CR1 |= SPI_CR1_SPE;
    if (SPI1->SR & SPI_SR_MODF) return SPI_MODE_FAULT;
    if ((SPI1->CR1 & (SPI_CR1_SSI | SPI_CR1_SPE)) != (SPI_CR1_SSI | SPI_CR1_SPE)) return SPI_ENABLE;

    uint32_t start = bringup_millis();
    volatile uint8_t *tx = (volatile uint8_t *)&SPI1->TXDR;
    phase = PHASE_FIRST_TXP;
    enum SpiError error = wait_spi(SPI_SR_TXP, start, SPI_TXP_TIMEOUT);
    if (error) return error;

    /* Present the first byte before CSTART, so the master has data to clock. */
    *tx = frame_byte(bytes, 0, color);
    enqueued = 1;
    phase = PHASE_CSTART;
    SPI1->CR1 |= SPI_CR1_CSTART;
    /* A one-byte transfer may have already completed when CR1 is sampled. */
    error = wait_spi(SPI_SR_EOT, start, SPI_CSTART_TIMEOUT);
    if (error) return error;

    phase = PHASE_TXP;
    while (enqueued < count) {
        error = wait_spi(SPI_SR_TXP, start, SPI_TXP_TIMEOUT);
        if (error) return error;
        *tx = frame_byte(bytes, enqueued, color);
        ++enqueued;
    }
    phase = PHASE_EOT;
    /* TSIZE > 0: TXC mirrors EOT and is cleared with EOTC. */
    error = wait_spi(SPI_SR_EOT, start, SPI_EOT_TIMEOUT);
    if (error) return error;

    /* ES0392 2.22.2 and 2.22.6. Let the final SCK pulse finish before disabling. */
    bringup_delay(2);
    phase = PHASE_DISABLE;
    if (SPI1->SR & SPI_SR_MODF) return SPI_MODE_FAULT;
    SPI1->IFCR = SPI_IFCR_EOTC | SPI_IFCR_TXTFC;
    SPI1->CR1 &= ~SPI_CR1_SPE;
    if ((SPI1->CR1 & (SPI_CR1_SSI | SPI_CR1_SPE)) != SPI_CR1_SSI) return SPI_ENABLE;
    return SPI_OK;
}

static void command(unsigned stage, uint8_t cmd, const uint8_t *params, uint16_t count)
{
    last_command = cmd;
    enum SpiError error = transfer(false, &cmd, 1, 0);
    if (!error && count) error = transfer(true, params, count, 0);
    if (error) display_fail(stage, error);
}

static void panel_init(void)
{
    const uint8_t format = 0x55, orientation = 0x60;
    GPIOB->BSRR = LCD_RESET;
    bringup_delay(150);
    command(3, 0x11, NULL, 0); /* SLPOUT */
    bringup_delay(120);
    command(3, 0x3a, &format, 1);
    command(3, 0x36, &orientation, 1);
    command(3, 0x21, NULL, 0);
    command(3, 0x13, NULL, 0);
    command(3, 0x29, NULL, 0);
    bringup_delay(20);
}

static void fill(uint16_t color)
{
    const uint8_t columns[] = { 0, 0, (LCD_WIDTH - 1U) >> 8, (LCD_WIDTH - 1U) & 0xff };
    for (unsigned y = 0; y < LCD_HEIGHT; y += STRIP_ROWS) {
        unsigned last = y + STRIP_ROWS - 1U;
        const uint8_t rows[] = { y >> 8, y & 0xff, last >> 8, last & 0xff };
        command(4, 0x2a, columns, sizeof columns);
        command(4, 0x2b, rows, sizeof rows);
        command(4, 0x2c, NULL, 0);
        enum SpiError error = transfer(true, NULL, 2U * LCD_WIDTH * STRIP_ROWS, color);
        if (error) display_fail(4, error);
    }
}

void bringup_main(void)
{
    static const uint16_t colors[] = { 0xf800, 0x07e0, 0x001f, 0xffff, 0x0000 };

    bringup_platform_init();
    bringup_led_init();
    bringup_stage(1);
    display_pins();
    spi_init();
    bringup_stage(2); /* PB0 remains low during this stage. */
    panel_init();
    bringup_stage(3);
    bringup_stage_code = 4;
    for (;;) {
        for (unsigned i = 0; i < sizeof colors / sizeof colors[0]; ++i) {
            fill(colors[i]);
            bringup_led_set(true);
            bringup_delay(100);
            bringup_led_set(false);
            bringup_delay(1900);
        }
    }
}
