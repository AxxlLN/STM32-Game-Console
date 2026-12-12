#ifndef DISPLAY_DMA_JOB_H
#define DISPLAY_DMA_JOB_H
#include <stdbool.h>
#include <stdint.h>

#define DMA_LCD_W 240U
#define DMA_LCD_H 320U
#define DMA_FRAME_BYTES (DMA_LCD_W * DMA_LCD_H * 2U)
#define DMA_STRIP_ROWS 32U
#define DMA_STRIP_BYTES (DMA_LCD_W * DMA_STRIP_ROWS * 2U)
#define DMA_UNIT_MAX 61440U
#define DMA_LINE 32U

enum DmaOwner { SLOT_FREE, SLOT_RENDER, SLOT_READY, SLOT_ACTIVE };
enum DmaState { JOB_IDLE, JOB_READY, JOB_SHIFT, JOB_GUARD, JOB_FAILED };
enum DmaSignal { SIGNAL_TC = 1, SIGNAL_EOT = 2 };
enum { DMA_EVENT_FIFO = 1U, DMA_EVENT_DIRECT = 4U, DMA_EVENT_TRANSFER = 8U };
enum DmaError {
    DMA_BAD_ARGUMENT = 0x50, DMA_BUSY, DMA_STREAM, DMA_MUX, DMA_SPI,
    DMA_TIMEOUT, DMA_SETUP, DMA_ABORT, DMA_CLOCK, DMA_CYCLE_COUNTER, DMA_CS_LOW,
    DMA_FIFO_ERROR, DMA_FIFO_PREFILL_TIMEOUT, DMA_SPI_PRIME_TIMEOUT, DMA_INTEGRITY
};
typedef struct {
    uint8_t *data;
    uint32_t length;
    enum DmaOwner owner;
} DmaSlot;
typedef struct {
    enum DmaState state;
    DmaSlot *slot;
    uint32_t remaining, offset, block, started, guard_start, timeout_cycles;
    uint32_t sck, core_hz, error;
    bool recoverable;
} DmaJob;

bool dma_cache_span(uintptr_t address, uint32_t bytes);
unsigned dma_stream_error(unsigned flags);
bool dma_slot_render(DmaSlot *slot, uint32_t length);
bool dma_slot_publish(DmaSlot *slot);
unsigned dma_job_begin(DmaJob *job, unsigned x, unsigned y, unsigned w, unsigned h);
unsigned dma_job_submit(DmaJob *job, DmaSlot *slot);
void dma_job_poll(DmaJob *job);
bool dma_job_recover(DmaJob *job);

/* A single owner calls the public API. Board hooks deliver ISR events through status(). */
unsigned dma_hw_window(unsigned x, unsigned y, unsigned w, unsigned h);
unsigned dma_hw_launch(const uint8_t *data, uint16_t count);
unsigned dma_hw_status(unsigned *signals);
void dma_hw_finish_block(void);
void dma_hw_close(void);
bool dma_hw_abort(unsigned error);
uint32_t dma_hw_cycles(void);
#endif
