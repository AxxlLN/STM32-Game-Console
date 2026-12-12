#include "job.h"
#include <stddef.h>

_Static_assert(DMA_UNIT_MAX <= UINT16_MAX && DMA_UNIT_MAX % DMA_LINE == 0,
               "DMA units fit TSIZE and NDTR and end at a cache-line boundary");

unsigned dma_stream_error(unsigned flags)
{
    if (flags & (DMA_EVENT_DIRECT | DMA_EVENT_TRANSFER)) return DMA_STREAM;
    return (flags & DMA_EVENT_FIFO) ? DMA_FIFO_ERROR : 0;
}

bool dma_cache_span(uintptr_t address, uint32_t bytes)
{
    return bytes && !((address | bytes) & (DMA_LINE - 1U)) && bytes <= UINTPTR_MAX - address;
}

bool dma_slot_render(DmaSlot *slot, uint32_t length)
{
    if (slot->owner != SLOT_FREE || length > DMA_FRAME_BYTES ||
        !dma_cache_span((uintptr_t)slot->data, length)) return false;
    slot->length = length;
    slot->owner = SLOT_RENDER;
    return true;
}

bool dma_slot_publish(DmaSlot *slot)
{
    if (slot->owner != SLOT_RENDER) return false;
    slot->owner = SLOT_READY;
    return true;
}

static void fail(DmaJob *job, unsigned error)
{
    job->error = error;
    job->recoverable = dma_hw_abort(error);
    if (job->recoverable && job->slot) {
        job->slot->owner = SLOT_FREE;
        job->slot = NULL;
    }
    job->state = JOB_FAILED;
}

static unsigned launch(DmaJob *job)
{
    unsigned length = job->slot->length - job->offset;
    job->block = length < DMA_UNIT_MAX ? length : DMA_UNIT_MAX;
    unsigned error = dma_hw_launch(job->slot->data + job->offset, job->block);
    if (error) {
        fail(job, error);
        return error;
    }
    job->started = dma_hw_cycles();
    job->timeout_cycles = (job->block * 8000U / job->sck + 51U) * (job->core_hz / 1000U);
    job->state = JOB_SHIFT;
    return 0;
}

unsigned dma_job_begin(DmaJob *job, unsigned x, unsigned y, unsigned w, unsigned h)
{
    if (job->state != JOB_IDLE) return DMA_BUSY;
    if (!w || !h || x >= DMA_LCD_W || y >= DMA_LCD_H || w > DMA_LCD_W - x ||
        h > DMA_LCD_H - y || !dma_cache_span(0, w * h * 2U) ||
        !job->core_hz || !job->sck) return DMA_BAD_ARGUMENT;
    unsigned error = dma_hw_window(x, y, w, h);
    if (error) {
        fail(job, error);
        return error;
    }
    job->remaining = w * h * 2U;
    job->state = JOB_READY;
    return 0;
}

unsigned dma_job_submit(DmaJob *job, DmaSlot *slot)
{
    if (job->state != JOB_READY) return DMA_BUSY;
    if (slot->owner != SLOT_READY || slot->length > job->remaining ||
        !dma_cache_span((uintptr_t)slot->data, slot->length)) return DMA_BAD_ARGUMENT;
    slot->owner = SLOT_ACTIVE;
    job->slot = slot;
    job->offset = 0;
    return launch(job);
}

void dma_job_poll(DmaJob *job)
{
    if (job->state != JOB_SHIFT && job->state != JOB_GUARD) return;
    unsigned signals;
    unsigned error = dma_hw_status(&signals);
    if (error) {
        fail(job, error);
        return;
    }
    uint32_t now = dma_hw_cycles();
    if (job->state == JOB_SHIFT) {
        if ((signals & (SIGNAL_TC | SIGNAL_EOT)) == (SIGNAL_TC | SIGNAL_EOT)) {
            job->guard_start = now;
            job->state = JOB_GUARD;
        } else if (now - job->started >= job->timeout_cycles) {
            fail(job, DMA_TIMEOUT);
        }
        return;
    }
    /* Wait a complete SCK period after observing hardware EOT/TXC. */
    if (now - job->guard_start < (job->core_hz + job->sck - 1U) / job->sck + 8U) return;
    dma_hw_finish_block();
    job->offset += job->block;
    job->remaining -= job->block;
    if (job->offset < job->slot->length) {
        (void)launch(job);
        return;
    }
    job->slot->owner = SLOT_FREE;
    job->slot = NULL;
    if (job->remaining) {
        job->state = JOB_READY;
    } else {
        dma_hw_close();
        job->state = JOB_IDLE;
    }
}

bool dma_job_recover(DmaJob *job)
{
    if (job->state != JOB_FAILED || !job->recoverable) return false;
    job->remaining = 0;
    job->state = JOB_IDLE;
    return true;
}
