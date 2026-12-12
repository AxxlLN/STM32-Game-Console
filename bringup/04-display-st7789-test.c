#include "st7789/display.h"
#include "platform.h"
#include <stddef.h>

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
const uint32_t lcd_transport = 1U;
static uint16_t requested, enqueued;
static enum SpiPhase phase;

static void spi_reset(void)
{
    RCC->APB2RSTR |= RCC_APB2RSTR_SPI1RST;
    (void)RCC->APB2RSTR;
    RCC->APB2RSTR &= ~RCC_APB2RSTR_SPI1RST;
    (void)RCC->APB2RSTR;
}

static void spi_pins(void)
{
    /* AF5 only for PA5 and PA7. PA13/PA14 stay in their reset debug mux. */
    const unsigned sck_af = 5U * 4U, mosi_af = 7U * 4U;
    MODIFY_REG(GPIOA->AFR[0], (15U << sck_af) | (15U << mosi_af),
               (5U << sck_af) | (5U << mosi_af));
    GPIOA->OTYPER &= ~((1U << 5) | (1U << 7));
    MODIFY_REG(GPIOA->OSPEEDR, (3U << 10) | (3U << 14), (1U << 10) | (1U << 14));
    bringup_gpio_mode(GPIOA, 5, 2, 2);
    bringup_gpio_mode(GPIOA, 7, 2, 2);
}

static void save_failure(enum SpiError reason)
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
    bringup_spi_failure.command = bringup_lcd.last_command;
    bringup_spi_failure.dc = bringup_lcd.dc;
    bringup_spi_failure.frames_requested = requested;
    bringup_spi_failure.frames_enqueued = enqueued;
    bringup_spi_failure.phase = phase;
    bringup_spi_failure.reason = reason;
}

static _Noreturn void init_fail(enum SpiError reason)
{
    save_failure(reason);
    lcd_fail(reason);
}

void lcd_bus_init(void)
{
    phase = PHASE_CLOCK;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;

    /*
     * Keep SPI123SEL on its reset source PLL1Q. RM0433 requires both
     * kernel clock sources to run during a mux switch, even after reset.
     * HSI / 10 * 60 / 6 = 64 MHz on PLL1Q; SYSCLK remains on HSI.
     */
    if ((RCC->D2CCIP1R & RCC_D2CCIP1R_SPI123SEL) != 0U) init_fail(SPI_CLOCK_CONFIG);
    MODIFY_REG(RCC->PLLCKSELR, RCC_PLLCKSELR_PLLSRC | RCC_PLLCKSELR_DIVM1,
               RCC_PLLCKSELR_PLLSRC_HSI | (10U << RCC_PLLCKSELR_DIVM1_Pos));
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLL1RGE | RCC_PLLCFGR_PLL1VCOSEL |
               RCC_PLLCFGR_PLL1FRACEN | RCC_PLLCFGR_DIVP1EN | RCC_PLLCFGR_DIVQ1EN | RCC_PLLCFGR_DIVR1EN,
               RCC_PLLCFGR_PLL1RGE_2 | RCC_PLLCFGR_DIVQ1EN);
    RCC->PLL1DIVR = (59U << RCC_PLL1DIVR_N1_Pos) | (1U << RCC_PLL1DIVR_P1_Pos) |
                   (5U << RCC_PLL1DIVR_Q1_Pos) | (1U << RCC_PLL1DIVR_R1_Pos);
    RCC->CR |= RCC_CR_PLL1ON;
    if (!bringup_wait(&RCC->CR, RCC_CR_PLL1RDY, RCC_CR_PLL1RDY, 20U)) init_fail(SPI_PLL_LOCK);
    spi_reset();

    /* 8-bit frames, one-byte FIFO threshold, PLL1Q / 64 = 1 MHz nominal. */
    MODIFY_REG(SPI1->CFG1, SPI_CFG1_DSIZE | SPI_CFG1_MBR,
               (7U << SPI_CFG1_DSIZE_Pos) | (5U << SPI_CFG1_MBR_Pos));

    /* After reset SSI is low. Drive inactive software NSS before entering master mode. */
    phase = PHASE_SSI;
    SPI1->CR1 = SPI_CR1_SSI;
    if ((SPI1->CR1 & (SPI_CR1_SSI | SPI_CR1_SPE)) != SPI_CR1_SSI)
        init_fail(SPI_ENABLE);

    phase = PHASE_SOFT_NSS;
    SPI1->CFG2 = SPI_NSS_CONFIG | SPI_CFG2_COMM_0; /* SSIOP=0, MASTER=0. */
    if (SPI1->SR & SPI_SR_MODF) init_fail(SPI_MODE_FAULT);
    if ((SPI1->CFG2 & SPI_NSS_MODE_MASK) != SPI_NSS_CONFIG)
        init_fail(SPI_MASTER_CONFIG);
    __DSB();

    phase = PHASE_MASTER;
    SPI1->CFG2 |= SPI_CFG2_MASTER | SPI_CFG2_AFCNTR;
    if (SPI1->SR & SPI_SR_MODF) init_fail(SPI_MODE_FAULT);
    if ((SPI1->CFG2 & SPI_NSS_MODE_MASK) != (SPI_NSS_CONFIG | SPI_CFG2_MASTER))
        init_fail(SPI_MASTER_CONFIG);
    spi_pins();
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

static enum SpiError transfer(const uint8_t *bytes, uint16_t count)
{
    requested = count;
    enqueued = 0;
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
    *tx = bytes[0];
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
        *tx = bytes[enqueued];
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

unsigned lcd_bus_write(const uint8_t *bytes, uint16_t count)
{
    enum SpiError error = transfer(bytes, count);
    if (error) save_failure(error);
    return error;
}
