#ifdef CONSOLE_RTOS
#include "system_core.h"
#endif
#include "diagnostics.h"
#include "../platform.h"
#include "../display_hw_spi/link.h"
#ifdef DISPLAY_HIGHSPEED
#include "../display_highspeed/highspeed.h"
static bool high_end_observed;
static volatile bool high_irq_snapshot;
#endif
#ifdef PERFORMANCE_CPU_MHZ
#include "../performance_clock/performance.h"
_Noreturn void performance_exception(void);
#endif

#define PIN_SCK (1U << 5)
#define PIN_MISO (1U << 6)
#define PIN_MOSI (1U << 7)
#define PIN_RESET (1U << 0)
#define PIN_DC (1U << 1)
#define PIN_CS (1U << 15)
#define DMA_REQ_SPI1_TX 38U
#define STREAM_ERRORS (DMA_LISR_TEIF0 | DMA_LISR_DMEIF0 | DMA_LISR_FEIF0)
#define STREAM_FLAGS (STREAM_ERRORS | DMA_LISR_TCIF0 | DMA_LISR_HTIF0)
#define STREAM_FIFO_CONFIG (DMA_SxFCR_FEIE | DMA_SxFCR_DMDIS | DMA_SxFCR_FTH)
#define FIFO_FULL (5U << DMA_SxFCR_FS_Pos)
#define SPI_ERRORS (SPI_SR_MODF | SPI_SR_OVR | SPI_SR_UDR | SPI_SR_CRCE | SPI_SR_TIFRE | SPI_SR_SUSP)
#define SPI_DONE (SPI_SR_EOT | SPI_SR_TXC)
#define SPI_ROLE (SPI_CFG2_MASTER | SPI_CFG2_SSM)
#define SPI_ROLE_MASK (SPI_ROLE | SPI_CFG2_SSIOP | SPI_CFG2_SSOE)
#define STREAM_CONFIG (DMA_SxCR_DIR_0 | DMA_SxCR_MINC | DMA_SxCR_TCIE | DMA_SxCR_TEIE | DMA_SxCR_DMEIE)
#define VECTOR_WORDS 166U
#define AXI_START 0x24000000U
#define AXI_END   0x24080000U

extern const uint32_t bringup_vectors[VECTOR_WORDS];
_Static_assert(DMA_LISR_FEIF0 == DMA_EVENT_FIFO && DMA_LISR_DMEIF0 == DMA_EVENT_DIRECT &&
               DMA_LISR_TEIF0 == DMA_EVENT_TRANSFER, "host and DMA1 Stream 0 event layout");
_Alignas(1024) static uint32_t dma_vectors[VECTOR_WORDS];
static volatile uint32_t irq_latched;
static volatile bool first_irq_snapshot;
static bool pins_ready, stream_ready;
enum PrefillPhase { PREFILL_NONE, PREFILL_DMA, PREFILL_SPI };
static enum PrefillPhase prefill_phase;
static uint32_t spi_prime_ndtr;
static const DmaProfile *profile;
static void snapshot(volatile DmaSnapshot *s);

static bool trace_launch(void)
{
    return !first_irq_snapshot && !bringup_display_dma.early.first.error;
}
static uint32_t prefill_start;
static uint16_t prefill_count;
static uint32_t current_cfg1;
static DmaFailure pending_check;

void dma_early_enter(enum DmaEarlyStage stage)
{
    if (bringup_display_dma.early.stage == EARLY_FIRST_FRAME) return;
    bringup_display_dma.early.stage = stage;
    bringup_display_dma.early.entered |= 1U << (stage - 1U);
}

void dma_failed_check(volatile const uint32_t *reg, uint32_t mask, uint32_t expected, uint32_t actual)
{
    pending_check.address = (uintptr_t)reg;
    pending_check.mask = mask;
    pending_check.expected = expected;
    pending_check.actual = actual;
}

bool dma_expect(volatile const uint32_t *reg, uint32_t mask, uint32_t expected)
{
    uint32_t actual = *reg;
    if ((actual & mask) == expected) return true;
    dma_failed_check(reg, mask, expected, actual);
    return false;
}

bool dma_wait_for_reg(volatile const uint32_t *reg, uint32_t mask, uint32_t expected, uint32_t ms)
{
    if (bringup_wait(reg, mask, expected, ms)) return true;
    dma_failed_check(reg, mask, expected, *reg);
    return false;
}

uint32_t dma_hw_cycles(void)
{
    return DWT->CYCCNT;
}

static void delay_cycles(uint32_t cycles)
{
    uint32_t start = dma_hw_cycles();
    while (dma_hw_cycles() - start < cycles) {}
}

bool board_lcd_prepare_counter(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    if (DWT->LSR & 1U) DWT->LAR = 0xc5acce55U;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
    uint32_t start = dma_hw_cycles();
    for (unsigned i = 0; i < 32; ++i) __NOP();
    uint32_t end = dma_hw_cycles();
    if (end != start) return true;
    dma_failed_check(&DWT->CYCCNT, UINT32_MAX, start + 1U, end);
    return false;
}

static void select_lcd(bool select)
{
    GPIOB->BSRR = select ? PIN_CS << 16 : PIN_CS;
}

static void turnaround(void)
{
    delay_cycles(bringup_display_dma.cpu_hz / 1000000U);
}

static void set_dc(bool data)
{
    GPIOB->BSRR = data ? PIN_DC : PIN_DC << 16;
    turnaround();
}

unsigned board_lcd_gpio_init(void)
{
    dma_early_enter(EARLY_GPIO);
    RCC->AHB4ENR |= RCC_AHB4ENR_GPIOAEN | RCC_AHB4ENR_GPIOBEN;
    (void)RCC->AHB4ENR;
    GPIOB->BSRR = PIN_CS | ((PIN_RESET | PIN_DC) << 16);
    GPIOA->BSRR = (PIN_SCK | PIN_MOSI) << 16;
    bringup_gpio_mode(GPIOB, 15, 0, 1);
    bringup_delay(2);
    uint32_t idr = GPIOB->IDR;
    bringup_display_dma.early.cs_initial_idr = idr;
    if (!(idr & PIN_CS)) {
        /* A weak pull-up checks the idle level, not continuity to ground.
           Give a settling input a bounded chance to release before enabling push-pull. */
        uint32_t start = bringup_millis();
        do { idr = GPIOB->IDR; }
        while (!(idr & PIN_CS) && bringup_millis() - start < 20U);
    }
    bringup_display_dma.early.cs_final_idr = idr;
    if (!(idr & PIN_CS)) {
        dma_failed_check(&GPIOB->IDR, PIN_CS, PIN_CS, idr);
        return DMA_CS_LOW;
    }
    GPIOB->OTYPER &= ~(PIN_CS | PIN_RESET | PIN_DC);
    GPIOA->OTYPER &= ~(PIN_SCK | PIN_MOSI);
    bringup_gpio_mode(GPIOB, 15, 1, 1);
    GPIOB->PUPDR &= ~(3U << 30);
    bringup_gpio_mode(GPIOB, 0, 1, 0);
    bringup_gpio_mode(GPIOB, 1, 1, 0);
    bringup_gpio_mode(GPIOA, 5, 1, 2);
    bringup_gpio_mode(GPIOA, 6, 0, 0);
    bringup_gpio_mode(GPIOA, 7, 1, 0);
    MODIFY_REG(GPIOA->AFR[0], (15U << 20) | (15U << 28), (5U << 20) | (5U << 28));
    MODIFY_REG(GPIOA->OSPEEDR, (3U << 10) | (3U << 14), (2U << 10) | (2U << 14));
    pins_ready = true;
    return 0;
}

void board_lcd_reset(void)
{
    GPIOB->BSRR = PIN_RESET << 16;
    bringup_delay(160);
    GPIOB->BSRR = PIN_RESET;
    bringup_delay(150);
}

static bool spi_configure(void)
{
    RCC->APB2RSTR |= RCC_APB2RSTR_SPI1RST;
    (void)RCC->APB2RSTR;
    RCC->APB2RSTR &= ~RCC_APB2RSTR_SPI1RST;
    (void)RCC->APB2RSTR;
    SPI1->CR1 = SPI_CR1_SSI;
    if (!dma_expect(&SPI1->CR1, SPI_CR1_SSI | SPI_CR1_SPE, SPI_CR1_SSI)) return false;
    SPI1->CFG1 = current_cfg1;
    SPI1->CFG2 = SPI_CFG2_SSM | SPI_CFG2_COMM_0;
    if (!dma_expect(&SPI1->CFG2, SPI_ROLE_MASK, SPI_CFG2_SSM) ||
        !dma_expect(&SPI1->SR, SPI_SR_MODF, 0)) return false;
    __DSB();
    SPI1->CFG2 |= SPI_CFG2_MASTER | SPI_CFG2_AFCNTR;
    return dma_expect(&SPI1->CFG1, UINT32_MAX, current_cfg1) &&
           dma_expect(&SPI1->CFG2, SPI_ROLE_MASK, SPI_ROLE) && dma_expect(&SPI1->SR, SPI_SR_MODF, 0);
}

unsigned board_lcd_set_rate(unsigned sck)
{
    dma_early_enter(EARLY_SPI);
    const unsigned ready = RCC_CR_PLL1RDY | RCC_CR_PLL2RDY;
    if (!dma_expect(&RCC->CR, ready, ready)) return DMA_CLOCK;
    if (!dma_expect(&GPIOB->ODR, PIN_CS, PIN_CS) ||
        (stream_ready && !dma_expect(&DMA1_Stream0->CR, DMA_SxCR_EN, 0)) ||
        ((RCC->APB2ENR & RCC_APB2ENR_SPI1EN) && !dma_expect(&SPI1->CR1, SPI_CR1_SPE, 0)))
        return DMA_BUSY;
#ifdef PERFORMANCE_CPU_MHZ
    if (!dma_expect(&RCC->CR, RCC_CR_PLL3RDY, RCC_CR_PLL3RDY)) return DMA_CLOCK;
#ifdef DISPLAY_HIGHSPEED
    const HighClock target = high_clock(sck);
    if (!target.sck && sck != 1000000U) return DMA_CLOCK;
    uint32_t mux = (uint32_t)(target.sck ? target.mux : 1U) << RCC_D2CCIP1R_SPI123SEL_Pos;
    uint32_t kernel = target.sck ? target.kernel : 64000000U;
#else
    uint32_t mux = sck == 12500000U ? RCC_D2CCIP1R_SPI123SEL_1 : RCC_D2CCIP1R_SPI123SEL_0;
    uint32_t kernel = sck == 12500000U ? 100000000U : 64000000U;
#endif
#else
    uint32_t mux = sck == 12500000U ? 0U : RCC_D2CCIP1R_SPI123SEL_0;
    uint32_t kernel = mux ? 64000000U : 100000000U;
#endif
    unsigned code = hw_lcd_prescaler(kernel, sck);
    if (code == HW_LCD_BAD_RATE) return DMA_CLOCK;
    MODIFY_REG(RCC->D2CCIP1R, RCC_D2CCIP1R_SPI123SEL, mux);
    if (!dma_expect(&RCC->D2CCIP1R, RCC_D2CCIP1R_SPI123SEL, mux)) return DMA_CLOCK;
    /* Allow the running-to-running kernel mux to settle with CS high. */
    turnaround();
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;
    current_cfg1 = (7U << SPI_CFG1_DSIZE_Pos) | (7U << SPI_CFG1_CRCSIZE_Pos) |
                   (code << SPI_CFG1_MBR_Pos);
    if (!spi_configure()) return DMA_SPI;
    bringup_gpio_mode(GPIOA, 5, 2, 2);
    bringup_gpio_mode(GPIOA, 7, 2, 0);
#ifdef DISPLAY_HIGHSPEED
    /* Preserve the tested slew at 1/12.5 MHz; use the datasheet's high-speed
       drive setting for the independent experimental images. */
    unsigned speed = sck > 12500000U ? 3U : 2U;
    MODIFY_REG(GPIOA->OSPEEDR, (3U << 10) | (3U << 14), (speed << 10) | (speed << 14));
    bringup_display_highspeed.sck_speed = speed;
#endif
    bringup_display_dma.kernel_hz = kernel;
    bringup_display_dma.prescaler = 2U << code;
    bringup_display_dma.sck_hz = kernel / (2U << code);
    return 0;
}

static unsigned await_spi(unsigned mask, uint32_t start)
{
    uint32_t sr;
    do {
        sr = SPI1->SR;
        if (sr & SPI_ERRORS) {
            dma_failed_check(&SPI1->SR, SPI_ERRORS, 0, sr);
            return DMA_SPI;
        }
        if ((sr & mask) == mask) return 0;
    } while (dma_hw_cycles() - start < bringup_display_dma.cpu_hz / 100U);
    dma_failed_check(&SPI1->SR, mask, mask, sr);
    return DMA_TIMEOUT;
}

static bool spi_arm(uint16_t count, bool dma)
{
    if (!count || !dma_expect(&SPI1->CR1, SPI_CR1_SSI | SPI_CR1_SPE, SPI_CR1_SSI) ||
        !dma_expect(&SPI1->CFG2, SPI_ROLE_MASK, SPI_ROLE) || !dma_expect(&SPI1->SR, SPI_ERRORS, 0))
        return false;
    SPI1->CFG1 = current_cfg1;
    SPI1->IFCR = SPI_IFCR_EOTC | SPI_IFCR_TXTFC;
    SPI1->CR2 = count;
    if (!dma_expect(&SPI1->CR2, SPI_CR2_TSIZE, count)) return false;
    if (dma) SPI1->CFG1 |= SPI_CFG1_TXDMAEN |
                           ((unsigned)(profile->spi_frames - 1U) << SPI_CFG1_FTHLV_Pos);
    SPI1->CR1 |= SPI_CR1_SPE;
    return dma_expect(&SPI1->CR1, SPI_CR1_SSI | SPI_CR1_SPE, SPI_CR1_SSI | SPI_CR1_SPE);
}

static void spi_finish(void)
{
    SPI1->IFCR = SPI_IFCR_EOTC | SPI_IFCR_TXTFC;
    SPI1->CR1 &= ~SPI_CR1_SPE;
    SPI1->CFG1 = current_cfg1;
}

static unsigned send_poll(const uint8_t *bytes, uint16_t count)
{
    if (!spi_arm(count, false)) return DMA_SPI;
    volatile uint8_t *port = (volatile uint8_t *)&SPI1->TXDR;
    uint32_t start = dma_hw_cycles();
    for (unsigned i = 0; i < count; ++i) {
        unsigned error = await_spi(SPI_SR_TXP, start);
        if (error) return error;
        *port = bytes[i];
        if (i == 0) SPI1->CR1 |= SPI_CR1_CSTART;
    }
    unsigned error = await_spi(SPI_DONE, start);
    if (error) return error;
    delay_cycles((bringup_display_dma.cpu_hz + bringup_display_dma.sck_hz - 1U) /
                 bringup_display_dma.sck_hz + 8U);
    if (!dma_expect(&SPI1->SR, SPI_ERRORS, 0)) return DMA_SPI;
    spi_finish();
    return 0;
}

unsigned board_lcd_command(uint8_t op, const uint8_t *data, unsigned length, bool keep_data)
{
    select_lcd(true);
    turnaround();
    set_dc(false);
    unsigned error = send_poll(&op, 1);
    if (!error && length) {
        set_dc(true);
        error = send_poll(data, length);
    }
    if (error) return error;
    if (keep_data) set_dc(true);
    else dma_hw_close();
    return 0;
}

void dma_hw_close(void)
{
#ifdef DISPLAY_HIGHSPEED
    highspeed_trace_close();
#endif
    turnaround();
    select_lcd(false);
    turnaround();
}

static void dma_interrupt(void)
{
    uint32_t start = dma_hw_cycles();
    unsigned raw_lisr = DMA1->LISR;
    unsigned flags = raw_lisr & STREAM_FLAGS;
    irq_latched |= flags;
    if (flags & DMA_LISR_TCIF0) ++bringup_display_dma.tc_irqs;
    if (flags & DMA_LISR_FEIF0) ++bringup_display_dma.early.fifo_irq_entries;
    if (!flags) ++bringup_display_dma.early.empty_irq_entries;
    if (flags & STREAM_ERRORS) {
        /* One error IRQ per attempt. Stop/recover in the foreground after capturing it. */
        NVIC_DisableIRQ(DMA1_Stream0_IRQn);
        ++bringup_display_dma.error_irqs;
#ifdef DISPLAY_HIGHSPEED
        snapshot(&bringup_display_highspeed.last_failure);
        high_irq_snapshot = true;
#endif
        if (!bringup_display_dma.early.first.error && !first_irq_snapshot) {
            bringup_display_dma.v4.first_irq_cycle = start;
            bringup_display_dma.early.first_irq_lisr = raw_lisr;
            bringup_display_dma.early.first_irq_ndtr = DMA1_Stream0->NDTR;
            board_lcd_snapshot();
            first_irq_snapshot = true;
        }
    }
    DMA1->LIFCR = flags;
    (void)DMA1->LISR;
    __DSB();
    bringup_display_dma.irq_cycles += dma_hw_cycles() - start;
#ifdef CONSOLE_RTOS
    system_spi_irq();
#endif
}

static uint32_t stream_control(void)
{
    return STREAM_CONFIG | ((unsigned)profile->priority << DMA_SxCR_PL_Pos) |
           (profile->memory_bytes == 4 ? DMA_SxCR_MSIZE_1 : 0U) |
           (profile->memory_beats == 4 ? DMA_SxCR_MBURST_0 : 0U);
}

static uint32_t stream_fifo(void)
{
    return DMA_SxFCR_FEIE | DMA_SxFCR_DMDIS |
           ((profile->dma_threshold_bytes / 4U - 1U) << DMA_SxFCR_FTH_Pos);
}

static void stream_configure(void)
{
    DMA1->LIFCR = STREAM_FLAGS;
    irq_latched = 0;
    DMA1_Stream0->CR = stream_control();
    DMA1_Stream0->FCR = stream_fifo();
    DMA1_Stream0->PAR = (uintptr_t)&SPI1->TXDR;
    NVIC_ClearPendingIRQ(DMA1_Stream0_IRQn);
}

static void mux_configure(void)
{
    DMAMUX1_ChannelStatus->CFR = 1U;
    DMAMUX1_Channel0->CCR = DMA_REQ_SPI1_TX;
}

#ifdef PERFORMANCE_CPU_MHZ
void performance_install_fault_vectors(void)
{
    for (unsigned i = 0; i < VECTOR_WORDS; ++i) dma_vectors[i] = bringup_vectors[i];
    for (unsigned i = 2; i <= 6; ++i) dma_vectors[i] = (uintptr_t)performance_exception;
    __DSB();
    SCB->VTOR = (uintptr_t)dma_vectors;
    __DSB();
    __ISB();
}
#endif

unsigned board_dma_irq_start(void)
{
    dma_early_enter(EARLY_DMA);
#if defined(DISPLAY_HIGHSPEED) && DISPLAY_DMA_PROFILE == HIGH_DMA_OPTIMIZED_ID
    profile = &high_optimized_dma_profile;
#else
    profile = dma_profile(DISPLAY_DMA_PROFILE);
#endif
    if (!profile) return DMA_SETUP;
    RCC->AHB1ENR |= RCC_AHB1ENR_DMA1EN;
    (void)RCC->AHB1ENR;
    if (!dma_expect(&RCC->AHB1ENR, RCC_AHB1ENR_DMA1EN, RCC_AHB1ENR_DMA1EN))
        return DMA_SETUP;
    stream_configure();
    if (!dma_expect(&DMA1_Stream0->CR, UINT32_MAX, stream_control()) ||
        !dma_expect(&DMA1_Stream0->PAR, UINT32_MAX, (uintptr_t)&SPI1->TXDR) ||
        !dma_expect(&DMA1_Stream0->FCR, STREAM_FIFO_CONFIG, stream_fifo()))
        return DMA_SETUP;
    dma_early_enter(EARLY_DMAMUX);
    mux_configure();
    if (!dma_expect(&DMAMUX1_Channel0->CCR, UINT32_MAX, DMA_REQ_SPI1_TX)) return DMA_MUX;
#ifdef PERFORMANCE_CPU_MHZ
    /* VTOR and the Stage 12 fault vectors were installed before clock setup. */
#else
    for (unsigned i = 0; i < VECTOR_WORDS; ++i) dma_vectors[i] = bringup_vectors[i];
#endif
    dma_vectors[16 + DMA1_Stream0_IRQn] = (uintptr_t)dma_interrupt;
#ifdef PERFORMANCE_CPU_MHZ
    /* The RAM table was installed before D-Cache. Publish the new IRQ vector
       before exception entry can fetch it. CMSIS rounds the covered lines. */
    if (SCB->CCR & SCB_CCR_DC_Msk)
        SCB_CleanDCache_by_Addr(&dma_vectors[16 + DMA1_Stream0_IRQn], sizeof(uint32_t));
#endif
    __DSB();
    SCB->VTOR = (uintptr_t)dma_vectors;
    __DSB();
    __ISB();
    NVIC_SetPriority(DMA1_Stream0_IRQn, 5);
    NVIC_EnableIRQ(DMA1_Stream0_IRQn);
    stream_ready = true;
    __enable_irq();
    return 0;
}

bool board_dma_cache_start(void)
{
    if (!DISPLAY_DMA_DCACHE) return dma_expect(&SCB->CCR, SCB_CCR_DC_Msk, 0);

    /* Keep the SWD record coherent while the framebuffer remains write-back cacheable. */
    if (!(MPU->TYPE & MPU_TYPE_DREGION_Msk)) {
        dma_failed_check(&MPU->TYPE, MPU_TYPE_DREGION_Msk, 1U << MPU_TYPE_DREGION_Pos, MPU->TYPE);
        return false;
    }
    if (!dma_expect(&MPU->CTRL, MPU_CTRL_ENABLE_Msk, 0)) return false;
    __DMB();
    MPU->RNR = 0;
#ifdef DISPLAY_HIGHSPEED
    MPU->RBAR = (uintptr_t)&bringup_display_highspeed;
#ifdef GRAPHICS_STAGE14
    const unsigned size_code = 13U; /* Four non-cacheable SWD records. */
#else
    const unsigned size_code = 12U; /* Three adjacent records, 8 KiB-aligned. */
#endif
#elif defined(PERFORMANCE_CPU_MHZ)
    MPU->RBAR = (uintptr_t)&bringup_performance_clock;
    const unsigned size_code = 11U; /* Combined, 4 KiB-aligned SWD record. */
#else
    MPU->RBAR = (uintptr_t)&bringup_display_dma;
    const unsigned size_code = 10U;
#endif
    MPU->RASR = MPU_RASR_XN_Msk | (3U << MPU_RASR_AP_Pos) | (1U << MPU_RASR_TEX_Pos) |
                MPU_RASR_S_Msk | (size_code << MPU_RASR_SIZE_Pos) | MPU_RASR_ENABLE_Msk;
    MPU->CTRL = MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_ENABLE_Msk;
    __DSB();
    __ISB();
    SCB_EnableDCache();
    return dma_expect(&SCB->CCR, SCB_CCR_DC_Msk, SCB_CCR_DC_Msk);
}

unsigned dma_hw_launch(const uint8_t *data, uint16_t count)
{
#ifdef DISPLAY_HIGHSPEED
    uint32_t setup_start = dma_hw_cycles();
    high_end_observed = false;
#endif
    dma_early_enter(EARLY_FIRST_DMA);
    uintptr_t address = (uintptr_t)data;
    if (!dma_cache_span(address, count) || !dma_profile_supports(profile, address, count) ||
        address < AXI_START || address >= AXI_END ||
        count > AXI_END - address || !dma_expect(&DMA1_Stream0->CR, DMA_SxCR_EN, 0) ||
        !dma_expect(&SPI1->CR1, SPI_CR1_SPE, 0) || !dma_expect(&SPI1->CFG1, SPI_CFG1_TXDMAEN, 0))
        return DMA_SETUP;
    DMA1->LIFCR = STREAM_FLAGS;
    (void)DMA1->LISR;
    __DSB();
    NVIC_ClearPendingIRQ(DMA1_Stream0_IRQn);
    irq_latched = 0;
    DMA1_Stream0->M0AR = address;
    DMA1_Stream0->NDTR = count;
#ifdef DISPLAY_HIGHSPEED
    uint32_t clean_start = dma_hw_cycles();
#endif
    if (SCB->CCR & SCB_CCR_DC_Msk) SCB_CleanDCache_by_Addr((void *)data, count);
    __DSB();
#ifdef DISPLAY_HIGHSPEED
    uint32_t clean = dma_hw_cycles() - clean_start;
#endif

    /* In M2P FIFO mode EN starts prefetching without a peripheral request (RM0433). */
    volatile DmaV4 *trace = &bringup_display_dma.v4;
    if (trace_launch()) {
        snapshot(&trace->before_launch);
        trace->before_cfgr = RCC->CFGR;
        trace->before_d1cfgr = RCC->D1CFGR;
        trace->before_d2cfgr = RCC->D2CFGR;
        trace->before_d2ccip1r = RCC->D2CCIP1R;
        unsigned slot = address >= trace->frame_base[1] ? 1U : 0U;
        trace->before_count = count;
        trace->before_slot = slot;
        trace->before_offset = address - trace->frame_base[slot];
        trace->before_ordinal = bringup_display_dma.blocks + 1U;
        trace->fifo_ready_cycle = trace->cstart_cycle = 0;
        trace->fifo_ready_fcr = trace->fifo_ready_ndtr = trace->primed_ndtr = 0;
        trace->enabled_cycle = dma_hw_cycles();
    }
    prefill_start = dma_hw_cycles();
    prefill_count = count;
    prefill_phase = PREFILL_DMA;
    DMA1_Stream0->CR |= DMA_SxCR_EN;
#ifdef DISPLAY_HIGHSPEED
    highspeed_trace_setup(dma_hw_cycles() - setup_start, clean);
#endif
    return 0;
}

#ifdef CONSOLE_RTOS
bool dma_hw_prefilling(void)
{
    return prefill_phase!=PREFILL_NONE;
}
#endif

unsigned dma_hw_status(unsigned *signals)
{
    unsigned flags = irq_latched | DMA1->LISR;
    unsigned error = dma_stream_error(flags);
    if (error) {
        dma_failed_check(&DMA1->LISR, STREAM_ERRORS, 0, flags);
        return error;
    }
    if (!dma_expect(&DMAMUX1_ChannelStatus->CSR, 1U, 0)) return DMA_MUX;
    if (prefill_phase == PREFILL_DMA) {
        *signals = 0;
        uint32_t fcr = DMA1_Stream0->FCR;
#if defined(DISPLAY_HIGHSPEED) && DISPLAY_DMA_PROFILE == HIGH_DMA_HALF_ID
        /* Match the startup watermark to the selected half threshold.
           An empty FIFO (FS=4) has a numerically larger encoding than half. */
        if (!high_dma_half_ready((fcr & DMA_SxFCR_FS) >> DMA_SxFCR_FS_Pos)) {
            const unsigned threshold = 2U << DMA_SxFCR_FS_Pos;
#else
        if ((fcr & DMA_SxFCR_FS) != FIFO_FULL) {
            const unsigned threshold = FIFO_FULL;
#endif
            if (dma_hw_cycles() - prefill_start < bringup_display_dma.cpu_hz / 1000U)
                return 0;
            dma_failed_check(&DMA1_Stream0->FCR, DMA_SxFCR_FS, threshold, fcr);
            return DMA_FIFO_PREFILL_TIMEOUT;
        }
        /* TXDMAEN opens requests once the DMA FIFO reaches the selected threshold. */
        spi_prime_ndtr = DMA1_Stream0->NDTR;
        if (trace_launch()) {
            bringup_display_dma.v4.fifo_ready_cycle = dma_hw_cycles();
            bringup_display_dma.v4.fifo_ready_fcr = fcr;
            bringup_display_dma.v4.fifo_ready_ndtr = spi_prime_ndtr;
        }
#ifdef DISPLAY_HIGHSPEED
        uint32_t arm_start = dma_hw_cycles();
#endif
        if (!spi_arm(prefill_count, true)) return DMA_SPI;
#ifdef DISPLAY_HIGHSPEED
        highspeed_trace_setup(dma_hw_cycles() - arm_start, 0);
#endif
        if (!profile->prime_spi) {
            if (trace_launch()) bringup_display_dma.v4.cstart_cycle = dma_hw_cycles();
            SPI1->CR1 |= SPI_CR1_CSTART;
#ifdef DISPLAY_HIGHSPEED
            highspeed_trace_start(dma_hw_cycles());
#endif
            prefill_phase = PREFILL_NONE;
        } else {
            prefill_start = dma_hw_cycles();
            prefill_phase = PREFILL_SPI;
        }
        return 0;
    }
    unsigned sr = SPI1->SR;
    if (sr & SPI_ERRORS) {
        dma_failed_check(&SPI1->SR, SPI_ERRORS, 0, sr);
        return DMA_SPI;
    }
    if (prefill_phase == PREFILL_SPI) {
        *signals = 0;
        uint32_t ndtr = DMA1_Stream0->NDTR;
        /* TXP=0 with a 1-frame threshold means no TX FIFO space. Also
           require request progress to avoid accepting stale status after SPE. */
        if (!(sr & SPI_SR_TXP) && ndtr + 8U <= spi_prime_ndtr) {
            if (trace_launch()) {
                bringup_display_dma.v4.primed_ndtr = ndtr;
                bringup_display_dma.v4.cstart_cycle = dma_hw_cycles();
            }
            SPI1->CR1 |= SPI_CR1_CSTART;
#ifdef DISPLAY_HIGHSPEED
            highspeed_trace_start(dma_hw_cycles());
#endif
            prefill_phase = PREFILL_NONE;
        } else if (dma_hw_cycles() - prefill_start >= bringup_display_dma.cpu_hz / 1000U) {
            if (ndtr + 8U > spi_prime_ndtr)
                dma_failed_check(&DMA1_Stream0->NDTR, UINT32_MAX, spi_prime_ndtr - 8U, ndtr);
            else
                dma_failed_check(&SPI1->SR, SPI_SR_TXP, 0, sr);
            return DMA_SPI_PRIME_TIMEOUT;
        }
        return 0;
    }
    *signals = (sr & SPI_DONE) == SPI_DONE ? SIGNAL_EOT : 0;
#ifdef DISPLAY_HIGHSPEED
    if (*signals && !high_end_observed) {
        high_end_observed = true;
        highspeed_trace_complete(dma_hw_cycles());
    }
#endif
    if (irq_latched & DMA_LISR_TCIF0) {
        if (!dma_expect(&DMA1_Stream0->NDTR, UINT32_MAX, 0)) return DMA_STREAM;
        if (!(DMA1_Stream0->CR & DMA_SxCR_EN)) *signals |= SIGNAL_TC;
    }
    return 0;
}

void dma_hw_finish_block(void)
{
    volatile DmaV4 *trace = &bringup_display_dma.v4;
    trace->completed_spi_sr = SPI1->SR;
    trace->completed_dma_flags = irq_latched;
    trace->completed_ndtr = DMA1_Stream0->NDTR;
    trace->completed_count = SPI1->CR2 & SPI_CR2_TSIZE;
    bringup_display_dma.tx_bytes += trace->completed_count;
    ++bringup_display_dma.blocks;
    spi_finish();
}

static void snapshot(volatile DmaSnapshot *s)
{
    if (RCC->APB2ENR & RCC_APB2ENR_SPI1EN) {
        s->spi_sr = SPI1->SR; s->spi_cr1 = SPI1->CR1; s->spi_cr2 = SPI1->CR2;
        s->spi_cfg1 = SPI1->CFG1; s->spi_cfg2 = SPI1->CFG2;
    }
    if (RCC->AHB1ENR & RCC_AHB1ENR_DMA1EN) {
        s->dma_lisr = DMA1->LISR | irq_latched; s->stream_cr = DMA1_Stream0->CR;
        s->ndtr = DMA1_Stream0->NDTR; s->par = DMA1_Stream0->PAR;
        s->m0ar = DMA1_Stream0->M0AR; s->fcr = DMA1_Stream0->FCR;
        s->mux_ccr = DMAMUX1_Channel0->CCR; s->mux_csr = DMAMUX1_ChannelStatus->CSR;
    }
    s->rcc_cr = RCC->CR; s->pllckselr = RCC->PLLCKSELR; s->pllcfgr = RCC->PLLCFGR;
    s->pll1divr = RCC->PLL1DIVR; s->pll2divr = RCC->PLL2DIVR;
    s->spi123sel = (RCC->D2CCIP1R & RCC_D2CCIP1R_SPI123SEL) >> RCC_D2CCIP1R_SPI123SEL_Pos;
    if (RCC->AHB4ENR & RCC_AHB4ENR_GPIOBEN) s->gpio_b_idr = GPIOB->IDR;
}

void board_lcd_snapshot(void)
{
    snapshot(&bringup_display_dma.snapshot);
}

#ifdef DISPLAY_HIGHSPEED
void highspeed_exception_snapshot(void)
{
    snapshot(&bringup_display_highspeed.last_failure);
    if (!bringup_display_dma.faults && !first_irq_snapshot)
        board_lcd_snapshot();
}
#endif

bool dma_hw_abort(unsigned error)
{
    volatile DmaEarly *diag = &bringup_display_dma.early;
    if (stream_ready) NVIC_DisableIRQ(DMA1_Stream0_IRQn);
    if (error == DMA_TIMEOUT && !pending_check.address && stream_ready) {
        if (!(irq_latched & DMA_LISR_TCIF0)) {
            dma_failed_check(&DMA1->LISR, DMA_LISR_TCIF0, DMA_LISR_TCIF0, DMA1->LISR);
        } else if (DMA1_Stream0->CR & DMA_SxCR_EN) {
            dma_failed_check(&DMA1_Stream0->CR, DMA_SxCR_EN, 0, DMA1_Stream0->CR);
        } else {
            dma_failed_check(&SPI1->SR, SPI_DONE, SPI_DONE, SPI1->SR);
        }
    }
    pending_check.early_stage = diag->stage;
    pending_check.rate_stage = bringup_display_dma.stage;
    pending_check.error = error;
#ifdef PERFORMANCE_CPU_MHZ
    performance_fail(error, (const volatile uint32_t *)(uintptr_t)pending_check.address,
                     pending_check.mask, pending_check.expected, pending_check.actual);
#endif
#ifdef DISPLAY_HIGHSPEED
    if (!high_irq_snapshot) snapshot(&bringup_display_highspeed.last_failure);
    high_irq_snapshot = false;
    if (error == DMA_SPI) ++bringup_display_highspeed.spi_errors;
#endif
    diag->last = pending_check;
    if (!diag->first.error) {
        if (!first_irq_snapshot) board_lcd_snapshot();
        if (RCC->AHB4ENR & RCC_AHB4ENR_GPIOBEN) {
            diag->gpio_b_moder = GPIOB->MODER; diag->gpio_b_pupdr = GPIOB->PUPDR;
            diag->gpio_b_odr = GPIOB->ODR; diag->gpio_b_otyper = GPIOB->OTYPER;
            diag->gpio_b_idr = GPIOB->IDR;
        }
        bringup_display_dma.v4.failure_cfgr = RCC->CFGR;
        bringup_display_dma.v4.failure_d1cfgr = RCC->D1CFGR;
        bringup_display_dma.v4.failure_d2cfgr = RCC->D2CFGR;
        bringup_display_dma.v4.failure_d2ccip1r = RCC->D2CCIP1R;
        diag->ahb4enr = RCC->AHB4ENR;
        diag->ahb1enr = RCC->AHB1ENR;
        diag->rcc_cfgr = RCC->CFGR; diag->rcc_d2cfgr = RCC->D2CFGR;
        diag->vtor = SCB->VTOR; diag->mpu_ctrl = MPU->CTRL; diag->scb_ccr = SCB->CCR;
        __DMB();
        diag->first = pending_check;
    }
    pending_check.address = pending_check.mask = pending_check.expected = pending_check.actual = 0;
    bringup_display_dma.error = error;
    ++bringup_display_dma.faults;
    prefill_phase = PREFILL_NONE;
    if (stream_ready) {
        DMA1_Stream0->CR &= ~DMA_SxCR_EN;
        if (!bringup_wait(&DMA1_Stream0->CR, DMA_SxCR_EN, 0, 2)) {
            /* This isolated image owns all of DMA1. Force a bus reset if EN cannot clear. */
            RCC->AHB1RSTR |= RCC_AHB1RSTR_DMA1RST;
            (void)RCC->AHB1RSTR;
            RCC->AHB1RSTR &= ~RCC_AHB1RSTR_DMA1RST;
            (void)RCC->AHB1RSTR;
            if (DMA1_Stream0->CR & DMA_SxCR_EN) return false;
        }
        stream_configure();
        mux_configure();
    }
    bool spi_ok = true;
    if (RCC->APB2ENR & RCC_APB2ENR_SPI1EN) spi_ok = spi_configure();
    if (stream_ready) NVIC_EnableIRQ(DMA1_Stream0_IRQn);
    if (pins_ready) {
        bringup_delay(1);
        select_lcd(false);
    }
    return spi_ok;
}
