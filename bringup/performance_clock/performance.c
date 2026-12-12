#include "performance.h"
#ifdef DISPLAY_HIGHSPEED
#include "../display_highspeed/highspeed.h"
#endif
#include "validate.h"
#include "../display_dma/diagnostics.h"
#include "../display_dma/render.h"
#include "../platform.h"

__attribute__((section(".performance_diag")))
volatile PerformanceRecord bringup_performance_clock;
extern uint8_t _performance_axi[];
static volatile PerformanceRecord *const record = &bringup_performance_clock;

static void snapshot(volatile PerformanceRegisters *r)
{
    r->cr = RCC->CR; r->cfgr = RCC->CFGR;
    r->d1cfgr = RCC->D1CFGR; r->d2cfgr = RCC->D2CFGR; r->d3cfgr = RCC->D3CFGR;
    r->pllckselr = RCC->PLLCKSELR; r->pllcfgr = RCC->PLLCFGR;
    r->pll1divr = RCC->PLL1DIVR; r->pll2divr = RCC->PLL2DIVR; r->pll3divr = RCC->PLL3DIVR;
    r->d2ccip1r = RCC->D2CCIP1R; r->apb4enr = RCC->APB4ENR; r->ahb2enr = RCC->AHB2ENR;
    r->cifr = RCC->CIFR;
    r->pwr_cr3 = PWR->CR3; r->pwr_csr1 = PWR->CSR1; r->pwr_d3cr = PWR->D3CR;
    r->flash_acr = FLASH->ACR;
    r->syscfg_pwrcr = (RCC->APB4ENR & RCC_APB4ENR_SYSCFGEN) ? SYSCFG->PWRCR : 0;
    r->ccr = SCB->CCR; r->cpacr = SCB->CPACR; r->cfsr = SCB->CFSR; r->hfsr = SCB->HFSR;
    r->itcmcr = SCB->ITCMCR; r->dtcmcr = SCB->DTCMCR; r->vtor = SCB->VTOR; r->mpu_ctrl = MPU->CTRL;
}

void performance_capture(void)
{
    record->spi_hz = bringup_display_dma.sck_hz;
    record->spi_kernel_hz = bringup_display_dma.kernel_hz;
    snapshot(&record->latest);
}

bool performance_wait(const volatile uint32_t *reg, uint32_t mask, uint32_t expected, unsigned ms)
{
    /* Use SysTick during ordinary operation and a finite instruction budget
       if the timebase itself stopped. SYSCLK may change inside this wait. */
    uint32_t start = bringup_millis();
    for (uint32_t n = 0, bound = ms * 480000U; n < bound; ++n) {
        if ((*reg & mask) == expected) return true;
        if (bringup_millis() - start >= ms) return false;
    }
    return false;
}

void performance_enter(enum PerformanceStage stage)
{
    record->stage = stage;
    record->entered |= 1U << (stage - 1U);
}

void performance_fail(unsigned error, const volatile uint32_t *reg, uint32_t mask,
                      uint32_t expected, uint32_t actual)
{
    if (record->error) return;
    record->first_stage = record->stage;
    record->first_addr = (uintptr_t)reg;
    record->first_mask = mask;
    record->first_expected = expected;
    record->first_actual = actual;
    snapshot(&record->first);
    __DMB();
    record->error = error;
}

_Noreturn void performance_stop(unsigned error)
{
    performance_fail(error, 0, 0, 0, 0);
    record->status = 3;
#ifdef DISPLAY_HIGHSPEED
    highspeed_record_stop(record->error, record->exception);
#endif
    performance_capture();
    /* Leave the higher Flash wait states and voltage in place. Only request
       HSI; never promote to another PLL/voltage configuration on a failure. */
    MODIFY_REG(RCC->CFGR, RCC_CFGR_SW, RCC_CFGR_SW_HSI);
    if (performance_wait(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_HSI, 20)) {
        __DSB();
        __ISB();
        bringup_tick_start(HSI_HZ);
        record->fallback_hsi = 1;
    }
    for (;;) {
        for (unsigned i = 0; i < 2; ++i) {
            bringup_led_set(true);
            bringup_delay(800);
            bringup_led_set(false);
            bringup_delay(250);
        }
        bringup_delay(1100);
    }
}

void performance_begin(void)
{
    record->magic = PERFORMANCE_MAGIC;
    record->version = 1;
    record->size = sizeof(*record) + sizeof(bringup_display_dma);
    record->status = 1;
    record->idcode = bringup_device_id;
    record->reset_flags = bringup_reset_flags;
    record->target_hz = PERFORMANCE_CPU_MHZ * 1000000U;
    performance_enter(PERF_SUPPLY);
    if ((record->idcode & 0xffff0fffU) != 0x20030450U) {
        performance_fail(PERF_BAD_REVISION, &DBGMCU->IDCODE, 0xffff0fffU, 0x20030450U, record->idcode);
        performance_stop(PERF_BAD_REVISION);
    }
    const uint32_t supply = PWR_CR3_SCUEN | PWR_CR3_LDOEN | PWR_CR3_BYPASS;
    if ((PWR->CR3 & supply) != PWR_CR3_LDOEN) {
        performance_fail(PERF_CLOCK_REGISTER, &PWR->CR3, supply, PWR_CR3_LDOEN, PWR->CR3);
        performance_stop(PERF_CLOCK_REGISTER);
    }
    if (!performance_wait(&PWR->CSR1, PWR_CSR1_ACTVOSRDY, PWR_CSR1_ACTVOSRDY, 25)) {
        performance_fail(PERF_CLOCK_REGISTER, &PWR->CSR1, PWR_CSR1_ACTVOSRDY, PWR_CSR1_ACTVOSRDY, PWR->CSR1);
        performance_stop(PERF_CLOCK_REGISTER);
    }
    if (SCB->CCR & SCB_CCR_DC_Msk) SCB_DisableDCache();
    if (SCB->CCR & SCB_CCR_IC_Msk) SCB_DisableICache();
    performance_install_fault_vectors();
    performance_capture();
}

static void memory_mismatch(volatile uint32_t *address, uint32_t expected, uint32_t actual)
{
    performance_fail(PERF_MEMORY_DATA, address, UINT32_MAX, expected, actual);
    performance_stop(PERF_MEMORY_DATA);
}

static inline void store_pair(volatile uint32_t *p, uint32_t lo, uint32_t hi)
{
    __asm volatile ("strd %1, %2, [%0]" :: "r"(p), "r"(lo), "r"(hi) : "memory");
}

static void memory_bank(unsigned bank, uintptr_t base)
{
    const uint32_t words = PERFORMANCE_SAMPLE_BYTES / sizeof(uint32_t), half = words / 2U;
    volatile PerformanceMemory *m = &record->memory[bank];
    volatile uint32_t * const p = (volatile uint32_t *)base;
    m->address = base;
    m->bytes = PERFORMANCE_SAMPLE_BYTES;
    for (unsigned pass = 0; pass < 2; ++pass) {
        uint32_t salt = pass ? UINT32_MAX : 0;
        uint32_t start = dma_hw_cycles();
        for (uint32_t n = 0; n < words; n += 2)
            store_pair(&p[n], performance_pattern((uintptr_t)&p[n], salt),
                       performance_pattern((uintptr_t)&p[n + 1], salt));
        __DSB();
        m->write_cycles += dma_hw_cycles() - start;
        start = dma_hw_cycles();
        for (uint32_t n = 0; n < words; ++n) {
            uint32_t value = p[n], expected = performance_pattern((uintptr_t)&p[n], salt);
            if (value != expected) memory_mismatch(&p[n], expected, value);
        }
        m->read_cycles += dma_hw_cycles() - start;
    }
    uint32_t start = dma_hw_cycles();
    for (uint32_t n = half; n < words; n += 2) store_pair(&p[n], 0xa5a5a5a5U, 0xa5a5a5a5U);
    __DSB();
    m->fill_cycles = dma_hw_cycles() - start;
    for (uint32_t n = half; n < words; ++n) {
        uint32_t value = p[n];
        if (value != 0xa5a5a5a5U) memory_mismatch(&p[n], 0xa5a5a5a5U, value);
    }
    start = dma_hw_cycles();
    for (uint32_t n = 0; n < half; n += 2) store_pair(&p[n + half], p[n], p[n + 1]);
    __DSB();
    m->copy_cycles = dma_hw_cycles() - start;
    for (uint32_t n = 0; n < half; ++n) {
        const uint32_t value = p[n + half], expected = performance_pattern((uintptr_t)&p[n], UINT32_MAX);
        if (value != expected) memory_mismatch(&p[n + half], expected, value);
    }
    m->passed = 1;
}

void performance_validate_memory_cpu(void)
{
    performance_enter(PERF_MEMORY);
    RCC->AHB2ENR |= RCC_AHB2ENR_SRAM1EN | RCC_AHB2ENR_SRAM2EN | RCC_AHB2ENR_SRAM3EN;
    (void)RCC->AHB2ENR;
    SCB->ITCMCR |= SCB_ITCMCR_EN_Msk;
    SCB->DTCMCR |= SCB_DTCMCR_EN_Msk;
    __DSB();
    __ISB();
    /* Leave address zero clear and use only detached, aligned scratch windows. */
    const uintptr_t addresses[] = {(uintptr_t)_performance_axi, 0x20001000U, 0x00001000U,
                                   0x30000000U, 0x30020000U, 0x30040000U, 0x38000000U};
    for (unsigned i = 0; i < PERFORMANCE_BANKS; ++i) memory_bank(i, addresses[i]);

    unsigned wraps = 0;
    (void)SysTick->CTRL; /* Discard a pending wrap from the memory tests. */
    uint32_t start = dma_hw_cycles();
    for (uint32_t n = 0; n < 4800000U && wraps < 3U; ++n)
        if (SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) ++wraps;
    record->dwt_cycles = dma_hw_cycles() - start;
    if (wraps != 3U || record->dwt_cycles < 2U * (record->cpu_hz / 1000U) ||
        record->dwt_cycles > 4U * (record->cpu_hz / 1000U)) {
        performance_fail(PERF_DWT, &DWT->CYCCNT, UINT32_MAX,
                         3U * (record->cpu_hz / 1000U), record->dwt_cycles);
        performance_stop(PERF_DWT);
    }

    start = dma_hw_cycles();
    record->integer_result = performance_integer(0);
    record->integer_cycles = dma_hw_cycles() - start;
    if (record->integer_result != PERF_INTEGER_EXPECTED) {
        performance_fail(PERF_CPU_DATA, &record->integer_result, UINT32_MAX,
                         PERF_INTEGER_EXPECTED, record->integer_result);
        performance_stop(PERF_CPU_DATA);
    }
    SCB->CPACR |= 0xfU << 20;
    __DSB();
    __ISB();
    start = dma_hw_cycles();
    record->fpu_bits = performance_fpu_bits(1.0f, 0.5);
    record->fpu_cycles = dma_hw_cycles() - start;
    if (record->fpu_bits != 0x44004000U) {
        performance_fail(PERF_FPU_DATA, &record->fpu_bits, UINT32_MAX, 0x44004000U, record->fpu_bits);
        performance_stop(PERF_FPU_DATA);
    }
}

void performance_enable_caches(void)
{
    performance_enter(PERF_CACHE);
    if (!board_dma_cache_start()) performance_stop(PERF_CACHE_STATE);
    if (DISPLAY_DMA_DCACHE) SCB_EnableICache();
    uint32_t mask = SCB_CCR_IC_Msk | SCB_CCR_DC_Msk;
    uint32_t actual = SCB->CCR & mask, expected = DISPLAY_DMA_DCACHE ? mask : 0;
    if (actual != expected) {
        performance_fail(PERF_CACHE_STATE, &SCB->CCR, mask, expected, actual);
        performance_stop(PERF_CACHE_STATE);
    }
    record->icache = (actual & SCB_CCR_IC_Msk) != 0;
    record->dcache = (actual & SCB_CCR_DC_Msk) != 0;
    performance_capture();
}

void performance_benchmark_render(uint8_t *frame)
{
    const enum DmaPattern patterns[] = {DRAW_RED, DRAW_GREEN, DRAW_BLUE, DRAW_WHITE,
                                      DRAW_BLACK, DRAW_BARS, DRAW_CHECKER, DRAW_BLACK};
    uint32_t start = dma_hw_cycles();
    for (unsigned n = 0; n < sizeof patterns / sizeof *patterns; ++n)
        for (unsigned y = 0; y < DMA_LCD_H; ++y)
            dma_render_row(frame + y * DMA_LCD_W * 2U, patterns[n], y);
    record->render_cycles = dma_hw_cycles() - start;
    record->render_frames = sizeof patterns / sizeof *patterns;
    record->render_bytes = record->render_frames * DMA_FRAME_BYTES;
}

void performance_finish(void)
{
    if (!performance_dma_counts(bringup_display_dma.stage, bringup_display_dma.frames,
                                bringup_display_dma.partials, bringup_display_dma.blocks,
                                bringup_display_dma.tc_irqs, bringup_display_dma.faults,
                                bringup_display_dma.error_irqs) ||
        record->frame_checked_mask != 0xffU)
        performance_stop(PERF_DMA_RESULT);

    static const uint32_t rates[] = {1000000U, 4000000U, 8000000U, 12500000U};
    for (unsigned i = 0; i < DMA_RATE_COUNT; ++i) {
        for (unsigned mode = 0; mode < DMA_MODE_COUNT; ++mode) {
            const volatile DmaPerf *p = &bringup_display_dma.stats[i][mode];
            if (p->sck_hz != rates[i] || p->isolated_frames != 2 || p->pipeline_frames != 8 ||
                p->rect_updates != 10 || !p->transport_cycles)
                performance_stop(PERF_DMA_RESULT);
            if (i == 3 && p->transport_cycles * 9U * rates[i] >
                (uint64_t)record->cpu_hz * DMA_FRAME_BYTES * p->isolated_frames * 80U)
                performance_stop(PERF_DMA_RESULT);
        }
    }
    performance_enter(PERF_DONE);
    performance_capture();
    record->status = 2; /* Transport and CPU tests finished. Inspect the panel separately. */
}

_Noreturn void performance_exception(void)
{
    __disable_irq();
    record->exception = __get_IPSR();
#ifdef DISPLAY_HIGHSPEED
    highspeed_exception_snapshot();
#endif
    performance_fail(PERF_EXCEPTION, &SCB->CFSR, UINT32_MAX, 0, SCB->CFSR);
    if (RCC->CIFR & RCC_CIFR_HSECSSF) RCC->CICR = RCC_CICR_HSECSSC;
    if (RCC->AHB1ENR & RCC_AHB1ENR_DMA1EN) {
        DMA1_Stream0->CR &= ~DMA_SxCR_EN;
        if (performance_wait(&DMA1_Stream0->CR, DMA_SxCR_EN, 0, 2) &&
            (RCC->APB2ENR & RCC_APB2ENR_SPI1EN))
            SPI1->CR1 &= ~SPI_CR1_SPE;
    }
    if (RCC->AHB4ENR & RCC_AHB4ENR_GPIOBEN) GPIOB->BSRR = 1U << 15;
    performance_stop(PERF_EXCEPTION);
}
