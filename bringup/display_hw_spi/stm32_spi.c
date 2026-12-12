#include "diagnostics.h"
#include "../platform.h"
#include "../st7789/display.h"

#define LCD_CS (1U << 15)
#define LCD_SDO (1U << 6)
#define SPI_TIMEOUT_CYCLES (HSI_HZ / 20U) /* 50 ms for each finite TSIZE. */
#define SPI_MODE_MASK (SPI_CFG2_MASTER | SPI_CFG2_SSM | SPI_CFG2_SSIOP | SPI_CFG2_SSOE)
#define SPI_MODE_VALUE (SPI_CFG2_MASTER | SPI_CFG2_SSM)

enum {
    ERR_KERNEL = 1, ERR_PLL, ERR_ENABLE, ERR_TSIZE, ERR_TXP, ERR_START, ERR_EOT,
    ERR_MODF, ERR_MODE, ERR_OVR, ERR_UDR, ERR_CRC, ERR_TI, ERR_SUSP,
    ERR_CS_LOW = 0x40, ERR_DWT = 0x41, ERR_SWITCH = 0x42
};
enum {
    PHASE_CLOCK = 1, PHASE_SSI, PHASE_SSM, PHASE_MASTER, PHASE_TSIZE, PHASE_ENABLE,
    PHASE_FIRST_TXP, PHASE_CSTART, PHASE_TXP, PHASE_EOT, PHASE_DISABLE, PHASE_GPIO
};

static uint32_t phase, requested, enqueued, clock_kernel, eot_guard;
static bool spi_initialized, cs_output_ready;

static void delay_cycles(uint32_t count)
{
    uint32_t start = DWT->CYCCNT;
    while (DWT->CYCCNT - start < count) {}
}

void display_hw_clock_start(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    if (DWT->LSR & 1U) DWT->LAR = 0xc5acce55U;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
    uint32_t start = DWT->CYCCNT;
    for (unsigned i = 0; i < 32U; ++i) __NOP();
    if (DWT->CYCCNT == start) lcd_fail(ERR_DWT);
}

void display_hw_gpio_init(void)
{
    phase = PHASE_GPIO;
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOAEN | RCC_AHB4ENR_GPIOBEN;
    (void)RCC->AHB4ENR;
    GPIOB->BSRR = LCD_CS | ((LCD_RESET | LCD_DC) << 16);
    GPIOA->BSRR = (LCD_SCK | LCD_MOSI) << 16;
    bringup_gpio_mode(GPIOB, 15, 0, 1);
    bringup_delay(2);
    if (!(GPIOB->IDR & LCD_CS)) lcd_fail(ERR_CS_LOW);
    GPIOB->OTYPER &= ~(LCD_CS | LCD_RESET | LCD_DC);
    GPIOA->OTYPER &= ~(LCD_SCK | LCD_MOSI);
    bringup_gpio_mode(GPIOB, 15, 1, 1);
    GPIOB->PUPDR &= ~(3U << 30);
    cs_output_ready = true;
    bringup_gpio_mode(GPIOB, 0, 1, 0);
    bringup_gpio_mode(GPIOB, 1, 1, 0);
    bringup_gpio_mode(GPIOA, 6, 0, 0);
    MODIFY_REG(GPIOA->AFR[0], (15U << 20) | (15U << 28), (5U << 20) | (5U << 28));
    MODIFY_REG(GPIOA->OSPEEDR, (3U << 10) | (3U << 14), (2U << 10) | (2U << 14));
    display_hw_gpio_mode(false);
}

void display_hw_gpio_mode(bool hardware)
{
    phase = PHASE_GPIO;
    if (!(GPIOB->ODR & LCD_CS) ||
        ((RCC->APB2ENR & RCC_APB2ENR_SPI1EN) && (SPI1->CR1 & SPI_CR1_SPE)))
        lcd_fail(ERR_SWITCH);
    GPIOA->BSRR = (LCD_SCK | LCD_MOSI) << 16;
    bringup_gpio_mode(GPIOA, 5, hardware ? 2U : 1U, hardware ? 2U : 0U);
    bringup_gpio_mode(GPIOA, 7, hardware ? 2U : 1U, 0);
}

void lcd_reset_pin(bool high)
{
    GPIOB->BSRR = high ? LCD_RESET : LCD_RESET << 16;
}

/* Same bitbang transport and read framing as 09. These hooks never change PA6 direction. */
void cs_pin_select(bool selected)
{
    GPIOB->BSRR = selected ? LCD_CS << 16 : LCD_CS;
}

void cs_pin_clock(bool high)
{
    GPIOA->BSRR = high ? LCD_SCK : LCD_SCK << 16;
}

void cs_pin_dc(bool data)
{
    GPIOB->BSRR = data ? LCD_DC : LCD_DC << 16;
}

void cs_pin_sda(bool high)
{
    GPIOA->BSRR = high ? LCD_MOSI : LCD_MOSI << 16;
}

void cs_pin_sda_output(bool output)
{
    MODIFY_REG(GPIOA->MODER, 3U << 14, (uint32_t)output << 14);
    __DSB();
}

uint8_t cs_pin_input(void)
{
    return (GPIOA->IDR & (LCD_SDO | LCD_MOSI)) >> 6;
}

void cs_half_period(void)
{
    delay_cycles(HSI_HZ / 200000U);
}

void cs_transaction_started(void)
{
    ++bringup_display_hardware_spi.transactions;
}

void cs_tx_count(unsigned count)
{
    bringup_display_hardware_spi.tx_bytes += count;
}

void hw_lcd_cs(bool selected)
{
    cs_pin_select(selected);
    if (selected) cs_transaction_started();
}

void hw_lcd_dc(bool data)
{
    cs_pin_dc(data);
}

void hw_lcd_guard(void)
{
    delay_cycles(HSI_HZ / 1000000U);
}

static void spi_reset(void)
{
    RCC->APB2RSTR |= RCC_APB2RSTR_SPI1RST;
    (void)RCC->APB2RSTR;
    RCC->APB2RSTR &= ~RCC_APB2RSTR_SPI1RST;
    (void)RCC->APB2RSTR;
}

static unsigned status_error(uint32_t sr)
{
    if (sr & SPI_SR_MODF) return ERR_MODF;
    if (sr & SPI_SR_OVR) return ERR_OVR;
    if (sr & SPI_SR_UDR) return ERR_UDR;
    if (sr & SPI_SR_CRCE) return ERR_CRC;
    if (sr & SPI_SR_TIFRE) return ERR_TI;
    if (sr & SPI_SR_SUSP) return ERR_SUSP;
    return 0;
}

static void set_kernel(uint32_t kernel)
{
    if ((RCC->D2CCIP1R & RCC_D2CCIP1R_SPI123SEL) != 0U) lcd_fail(ERR_KERNEL);
    if (kernel == clock_kernel && (RCC->CR & RCC_CR_PLL1RDY)) return;

    unsigned m, n, q;
    if (kernel == 64000000U) { m = 10; n = 60; q = 6; }
    else if (kernel == 100000000U) { m = 12; n = 75; q = 4; }
    else lcd_fail(ERR_KERNEL);

    /* Kernel mux stays on PLL1Q. CPU stays on HSI. Retune only with SPE clear. */
    RCC->CR &= ~RCC_CR_PLL1ON;
    if (!bringup_wait(&RCC->CR, RCC_CR_PLL1RDY, 0, 20U)) lcd_fail(ERR_PLL);
    MODIFY_REG(RCC->PLLCKSELR, RCC_PLLCKSELR_PLLSRC | RCC_PLLCKSELR_DIVM1,
               RCC_PLLCKSELR_PLLSRC_HSI | (m << RCC_PLLCKSELR_DIVM1_Pos));
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLL1RGE | RCC_PLLCFGR_PLL1VCOSEL |
               RCC_PLLCFGR_PLL1FRACEN | RCC_PLLCFGR_DIVP1EN | RCC_PLLCFGR_DIVQ1EN |
               RCC_PLLCFGR_DIVR1EN, RCC_PLLCFGR_PLL1RGE_2 | RCC_PLLCFGR_DIVQ1EN);
    RCC->PLL1DIVR = ((n - 1U) << RCC_PLL1DIVR_N1_Pos) | (1U << RCC_PLL1DIVR_P1_Pos) |
                   ((q - 1U) << RCC_PLL1DIVR_Q1_Pos) | (1U << RCC_PLL1DIVR_R1_Pos);
    RCC->CR |= RCC_CR_PLL1ON;
    if (!bringup_wait(&RCC->CR, RCC_CR_PLL1RDY, RCC_CR_PLL1RDY, 20U)) lcd_fail(ERR_PLL);
    clock_kernel = kernel;
}

void display_hw_set_rate(uint32_t kernel, uint32_t ceiling)
{
    phase = PHASE_CLOCK;
    requested = enqueued = 0;
    bringup_display_hardware_spi.requested_hz = ceiling;
    bringup_display_hardware_spi.actual_hz = 0;
    uint8_t mbr = hw_lcd_prescaler(kernel, ceiling);
    if (mbr == HW_LCD_BAD_RATE) lcd_fail(ERR_KERNEL);
    if (!(GPIOB->ODR & LCD_CS) ||
        ((RCC->APB2ENR & RCC_APB2ENR_SPI1EN) && (SPI1->CR1 & SPI_CR1_SPE)))
        lcd_fail(ERR_SWITCH);
    /* At reset VOS3 allows at most 50 MHz PCLK on Rev V with APB peripherals enabled. */
    MODIFY_REG(RCC->D2CFGR, RCC_D2CFGR_D2PPRE2, RCC_D2CFGR_D2PPRE2_DIV2);
    if ((RCC->D2CFGR & RCC_D2CFGR_D2PPRE2) != RCC_D2CFGR_D2PPRE2_DIV2) lcd_fail(ERR_KERNEL);
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;
    set_kernel(kernel);

    if (!spi_initialized) {
        spi_reset();
        phase = PHASE_SSI;
        SPI1->CR1 = SPI_CR1_SSI;
        if ((SPI1->CR1 & (SPI_CR1_SSI | SPI_CR1_SPE)) != SPI_CR1_SSI) lcd_fail(ERR_ENABLE);
        phase = PHASE_SSM;
        SPI1->CFG2 = SPI_CFG2_SSM | SPI_CFG2_COMM_0; /* simplex Tx, mode 0, MSB first */
        if (SPI1->SR & SPI_SR_MODF) lcd_fail(ERR_MODF);
        if ((SPI1->CFG2 & SPI_MODE_MASK) != SPI_CFG2_SSM) lcd_fail(ERR_MODE);
        __DSB();
        phase = PHASE_MASTER;
        SPI1->CFG2 |= SPI_CFG2_MASTER | SPI_CFG2_AFCNTR;
        if (SPI1->SR & SPI_SR_MODF) lcd_fail(ERR_MODF);
        if ((SPI1->CFG2 & SPI_MODE_MASK) != SPI_MODE_VALUE) lcd_fail(ERR_MODE);
        spi_initialized = true;
    }

    uint32_t cfg1 = (7U << SPI_CFG1_DSIZE_Pos) | (7U << SPI_CFG1_CRCSIZE_Pos) |
                    ((uint32_t)mbr << SPI_CFG1_MBR_Pos); /* FTHLV=0, DMA/CRC off */
    SPI1->CFG1 = cfg1;
    if (SPI1->CFG1 != cfg1) lcd_fail(ERR_MODE);
    unsigned divider = 2U << mbr;
    unsigned sck = kernel / divider;
    eot_guard = (HSI_HZ + sck - 1U) / sck + 8U;
    bringup_display_hardware_spi.actual_hz = sck;
    bringup_display_hardware_spi.kernel_hz = kernel;
    bringup_display_hardware_spi.prescaler = divider;
}

static unsigned wait_status(uint32_t mask, uint32_t start, unsigned timeout)
{
    do {
        uint32_t status = SPI1->SR;
        if (status & (SPI_SR_MODF | SPI_SR_OVR | SPI_SR_UDR | SPI_SR_CRCE | SPI_SR_TIFRE | SPI_SR_SUSP))
            return status_error(status);
        if ((status & mask) == mask || (timeout == ERR_START && (SPI1->CR1 & SPI_CR1_CSTART)))
            return 0;
    } while (DWT->CYCCNT - start < SPI_TIMEOUT_CYCLES);
    return timeout;
}

unsigned hw_lcd_transfer(const uint8_t *bytes, uint16_t count)
{
    phase = PHASE_TSIZE;
    requested = count;
    enqueued = 0;
    unsigned error = status_error(SPI1->SR);
    if (error) return error;
    if ((SPI1->CFG2 & SPI_MODE_MASK) != SPI_MODE_VALUE) return ERR_MODE;
    if ((SPI1->CR1 & (SPI_CR1_SSI | SPI_CR1_SPE)) != SPI_CR1_SSI) return ERR_ENABLE;
    if (!count) return ERR_TSIZE;
    SPI1->IFCR = SPI_IFCR_EOTC | SPI_IFCR_TXTFC;
    SPI1->CR2 = count;
    if ((SPI1->CR2 & SPI_CR2_TSIZE) != count) return ERR_TSIZE;
    phase = PHASE_ENABLE;
    SPI1->CR1 |= SPI_CR1_SPE;
    error = status_error(SPI1->SR);
    if (error) return error;
    if ((SPI1->CR1 & (SPI_CR1_SSI | SPI_CR1_SPE)) != (SPI_CR1_SSI | SPI_CR1_SPE)) return ERR_ENABLE;
    uint32_t start = DWT->CYCCNT;

    volatile uint8_t *tx = (volatile uint8_t *)&SPI1->TXDR;
    phase = PHASE_FIRST_TXP;
    error = wait_status(SPI_SR_TXP, start, ERR_TXP);
    if (error) return error;
    *tx = bytes[0];
    enqueued = 1;

    phase = PHASE_CSTART;
    SPI1->CR1 |= SPI_CR1_CSTART;
    error = wait_status(SPI_SR_EOT, start, ERR_START);
    if (error) return error;

    phase = PHASE_TXP;
    while (enqueued < count) {
        error = wait_status(SPI_SR_TXP, start, ERR_TXP);
        if (error) return error;
        *tx = bytes[enqueued++];
    }

    phase = PHASE_EOT;
    error = wait_status(SPI_SR_EOT | SPI_SR_TXC, start, ERR_EOT);
    if (error) return error;
    /* ES0392 2.22.2 and 2.22.6: retain the pins for at least one complete SCK cycle. */
    delay_cycles(eot_guard);
    phase = PHASE_DISABLE;
    error = status_error(SPI1->SR);
    if (error) return error;
    SPI1->IFCR = SPI_IFCR_EOTC | SPI_IFCR_TXTFC;
    SPI1->CR1 &= ~SPI_CR1_SPE;
    if ((SPI1->CR1 & (SPI_CR1_SSI | SPI_CR1_SPE)) != SPI_CR1_SSI) return ERR_ENABLE;
    cs_tx_count(count);
    return 0;
}

void display_hw_save_snapshot(void)
{
    volatile HwLcdSnapshot *s = &bringup_display_hardware_spi.snapshot;
    s->phase = phase;
    s->apb2enr = RCC->APB2ENR;
    if (s->apb2enr & RCC_APB2ENR_SPI1EN) {
        s->sr = SPI1->SR;
        s->cr1 = SPI1->CR1;
        s->cr2 = SPI1->CR2;
        s->cfg1 = SPI1->CFG1;
        s->cfg2 = SPI1->CFG2;
    }
    s->rcc_cr = RCC->CR;
    s->pllckselr = RCC->PLLCKSELR;
    s->pllcfgr = RCC->PLLCFGR;
    s->pll1divr = RCC->PLL1DIVR;
    s->spi123sel = RCC->D2CCIP1R & RCC_D2CCIP1R_SPI123SEL;
    s->chunk_requested = requested;
    s->chunk_enqueued = enqueued;
    if (RCC->AHB4ENR & RCC_AHB4ENR_GPIOAEN) s->gpioa_idr = GPIOA->IDR;
    if (RCC->AHB4ENR & RCC_AHB4ENR_GPIOBEN) s->gpiob_idr = GPIOB->IDR;
}

void display_hw_abort(void)
{
    /* An error while shifting aborts the partial packet after preserving the snapshot. */
    if (RCC->APB2ENR & RCC_APB2ENR_SPI1EN) spi_reset();
    if (cs_output_ready) {
        GPIOA->BSRR = LCD_SCK << 16;
        bringup_gpio_mode(GPIOA, 5, 1, 0);
        bringup_delay(1);
        cs_pin_select(false);
    }
}
