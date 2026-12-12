#ifndef DISPLAY_DMA_DIAGNOSTICS_H
#define DISPLAY_DMA_DIAGNOSTICS_H
#include "job.h"
#include "profile.h"
#include <stddef.h>

#define DMA_RATE_COUNT 4U
#define DMA_MODE_COUNT 2U
#define DMA_RECT_W 40U
#define DMA_RECT_H 32U

typedef struct {
    uint32_t spi_sr, spi_cr1, spi_cr2, spi_cfg1, spi_cfg2, dma_lisr, stream_cr, ndtr;
    uint32_t par, m0ar, fcr, mux_ccr, mux_csr, rcc_cr, pllckselr, pllcfgr;
    uint32_t pll1divr, pll2divr, spi123sel, gpio_b_idr;
} DmaSnapshot;
typedef struct {
    uint32_t sck_hz, mode, isolated_frames, pipeline_frames, rect_updates, generation_bytes;
    uint32_t blocks, errors;
    uint64_t transport_cycles, generation_cycles, pipeline_cycles, wait_cycles, service_cycles;
    uint64_t irq_cycles, rect_cycles;
} DmaPerf;

enum DmaEarlyStage {
    EARLY_STARTUP = 1, EARLY_GPIO, EARLY_CLOCK, EARLY_PLL_READY, EARLY_SPI,
    EARLY_LCD_RESET, EARLY_LCD_COMMANDS, EARLY_DMA, EARLY_DMAMUX, EARLY_FIRST_DMA,
    EARLY_FIRST_FRAME
};

typedef struct {
    uint32_t early_stage, rate_stage, error, address, mask, expected, actual;
} DmaFailure;

typedef struct {
    uint32_t stage, entered;
    uint32_t gpio_b_moder, gpio_b_pupdr, gpio_b_odr, gpio_b_otyper, gpio_b_idr, ahb4enr;
    uint32_t rcc_cfgr, rcc_d2cfgr, vtor, mpu_ctrl, scb_ccr, ahb1enr;
    uint32_t cs_initial_idr, cs_final_idr;
    DmaFailure first, last;
    uint32_t dbgmcu_idcode, fifo_irq_entries, empty_irq_entries;
    uint32_t first_irq_lisr, first_irq_ndtr, probes_completed;
} DmaEarly;

typedef struct {
    uint32_t profile, isolated_hz, requested_slot, repeats;
    uint32_t frame_base[2], isolated_done[2], hash_before[2], hash_after[2];
    uint32_t checksums_verified, before_count, before_slot, before_offset;
    uint32_t enabled_cycle, fifo_ready_cycle, cstart_cycle, first_irq_cycle;
    uint32_t fifo_ready_fcr, fifo_ready_ndtr, primed_ndtr, before_ordinal;
    DmaSnapshot before_launch;
    uint32_t before_cfgr, before_d1cfgr, before_d2cfgr, before_d2ccip1r;
    uint32_t failure_cfgr, failure_d1cfgr, failure_d2cfgr, failure_d2ccip1r;
    uint32_t completed_spi_sr, completed_dma_flags, completed_ndtr, completed_count;
} DmaV4;

typedef struct {
    uint32_t magic, version, stage, cpu_hz, sck_hz, kernel_hz, prescaler, cache_mode;
    uint32_t error, frames, partials, blocks, faults, tc_irqs, error_irqs, irq_cycles;
    uint32_t slot0, slot1, mode, state, tx_bytes, recoveries, pattern, scenario;
    DmaSnapshot snapshot;
    DmaPerf stats[DMA_RATE_COUNT][DMA_MODE_COUNT];
    DmaEarly early;
    DmaV4 v4;
    uint32_t reserved[200];
} DisplayDmaDiagnostics;

_Static_assert(sizeof(DmaPerf) == 88U && offsetof(DisplayDmaDiagnostics, snapshot) == 96U &&
               offsetof(DisplayDmaDiagnostics, stats) == 176U &&
               offsetof(DisplayDmaDiagnostics, early) == 0x370U && sizeof(DmaEarly) == 144U &&
               offsetof(DisplayDmaDiagnostics, v4) == 1024U &&
               offsetof(DmaV4, before_launch) == 96U && sizeof(DmaV4) == 224U && sizeof(DisplayDmaDiagnostics) == 2048U, "SWD ABI / dedicated MPU region");

extern volatile DisplayDmaDiagnostics bringup_display_dma;

#ifndef DISPLAY_DMA_DCACHE
#define DISPLAY_DMA_DCACHE 0
#endif
#ifndef DISPLAY_DMA_CPU200
#define DISPLAY_DMA_CPU200 0
#endif

uint32_t board_dma_clock_init(void);
unsigned board_lcd_set_rate(unsigned sck);
unsigned board_lcd_gpio_init(void);
void board_lcd_reset(void);
unsigned board_lcd_command(uint8_t op, const uint8_t *data, unsigned length, bool keep_data);
unsigned dma_lcd_init(void);
void board_lcd_snapshot(void);
unsigned board_dma_irq_start(void);
bool board_lcd_prepare_counter(void);
bool board_dma_cache_start(void);
void dma_early_enter(enum DmaEarlyStage stage);
void dma_failed_check(volatile const uint32_t *reg, uint32_t mask, uint32_t expected, uint32_t actual);
bool dma_expect(volatile const uint32_t *reg, uint32_t mask, uint32_t expected);
bool dma_wait_for_reg(volatile const uint32_t *reg, uint32_t mask, uint32_t expected, uint32_t ms);

#endif
