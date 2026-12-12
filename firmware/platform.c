#include "platform.h"
#include "../bringup/platform.h"
#include "../bringup/input_rgb/gpio.h"
#include "../bringup/graphics_dma2d/transport.h"
#include "../bringup/performance_clock/performance.h"
#include "../bringup/display_highspeed/highspeed.h"
#include "../storage/src/sdmmc.h"
#include "graphics_dma2d.h"
#include "storage.h"
#include "system_core.h"
#include <string.h>

__attribute__((section(".storage_diag"))) volatile ConsoleDiagnostics console_diagnostics;
__attribute__((section(".highspeed_diag"))) volatile HighspeedRecord bringup_display_highspeed;
__attribute__((section(".performance_dma_diag"))) _Alignas(2048) volatile DisplayDmaDiagnostics bringup_display_dma;

static volatile ConsoleDiagnostics *const diag=&console_diagnostics;
static struct { _Alignas(32) uint8_t before[32], pixels[DMA_FRAME_BYTES], after[32]; } buffers[2];
static GraphicsSpi spi;
static GfxFrames frames;
static GfxTransport transport;
static GfxDma2d dma2d;
static GfxRenderer renderer;
static Input input;
static Rgb rgb;
static GfxFrame *pending, *verified;
static bool combined, combined_tx;
static uint32_t previous_frame, expected_hash, animation;
static uint64_t frame_cycles;
static volatile uint32_t polls, missed, poll_max;
static uint32_t last_tick;
void storage_sd_irq(void);
bool dma_hw_prefilling(void);

void highspeed_trace_setup(uint32_t a,uint32_t b) { (void)a; (void)b; }
void highspeed_trace_complete(uint32_t a) { (void)a; }
void highspeed_trace_start(uint32_t a) { (void)a; }
void highspeed_trace_close(void) {}
void highspeed_record_stop(unsigned error,unsigned exception)
{
    diag->fault=error;
    diag->exception=exception;
    system_fault_capture(error);
}

uint32_t console_ms(void) { return system_ms(); }
uint32_t console_cycles(void) { return DWT->CYCCNT; }
void console_fault(unsigned code) { performance_stop(code); }

static void check(GfxResult result)
{
    if (result==GFX_OK || result==GFX_PENDING) return;
    diag->spi_errors=bringup_display_dma.faults;
    diag->dma2d_errors=dma2d.errors;
    performance_stop(0x2000U | (unsigned)result);
}

static uint32_t lock(void)
{
    uint32_t mask=__get_PRIMASK();
    __disable_irq();
    return mask;
}

bool console_event(InputEvent *event)
{
    uint32_t mask=lock();
    bool have=input_poll_event(&input,event);
    __set_PRIMASK(mask);
    return have;
}

InputSnapshot console_input(void)
{
    uint32_t mask=lock();
    InputSnapshot result=input_snapshot(&input);
    __set_PRIMASK(mask);
    return result;
}

void console_led(unsigned color)
{
    uint32_t mask=lock();
    rgb_set_color(&rgb,color&RGB_R,color&RGB_G,color&RGB_B);
    rgb_update(&rgb,system_ms());
    __set_PRIMASK(mask);
}

void console_input_sample(uint32_t now_ms, uint32_t missed_periods)
{
    const uint32_t now=DWT->CYCCNT, delta=now-last_tick;
    last_tick=now;
    if (polls && delta>poll_max) poll_max=delta;
    missed+=missed_periods;
    uint32_t mask=lock();
    if (input_update(&input,input_gpio_sample(),now_ms)) {
        const InputSnapshot state=input_snapshot(&input);
        diag->buttons_seen|=state.pressed;
        diag->buttons_released|=state.released;
        ++polls;
    }
    __set_PRIMASK(mask);
}

uint32_t console_poll_count(void) { return polls; }
uint32_t console_poll_max(void) { return poll_max; }

static void input_start(void)
{
    input_gpio_init();
    rgb_gpio_init(INPUT_RGB_ACTIVE_LOW);
    if (!input_init(&input,&input_defaults)) performance_stop(0x2010);
    rgb_init(&rgb,rgb_gpio_write,INPUT_RGB_ACTIVE_LOW);
    console_led(RGB_B);

    uint32_t *table=(uint32_t *)SCB->VTOR;
    table[16+SDMMC1_IRQn]=(uintptr_t)storage_sd_irq;
    SCB_CleanDCache_by_Addr(table,(16+SDMMC1_IRQn+1)*sizeof *table);
    __DSB();
    __ISB();

}

void console_platform_start(void)
{
    bringup_platform_init();
    bringup_led_init();
    diag->magic=CONSOLE_DIAG_MAGIC;
    diag->version=CONSOLE_DIAG_VERSION;
    diag->size=sizeof *diag;
    diag->device=bringup_device_id;
    diag->reset_flags=bringup_reset_flags;
    performance_begin();
    bringup_display_dma.magic=0x4c444d31;
    bringup_display_dma.version=4;
    bringup_display_dma.early.dbgmcu_idcode=bringup_device_id;
    diag->spi_profile=bringup_display_dma.v4.profile=DISPLAY_DMA_PROFILE;
    if (!board_lcd_prepare_counter() || board_lcd_gpio_init()) performance_stop(DMA_SETUP);
    diag->cpu_hz=spi.job.core_hz=board_dma_clock_init();
    if (!spi.job.core_hz) performance_stop(DMA_CLOCK);
    bringup_display_dma.cpu_hz=spi.job.core_hz;
    performance_enable_caches();
    diag->caches=((SCB->CCR & SCB_CCR_DC_Msk)?1U:0U)|((SCB->CCR & SCB_CCR_IC_Msk)?2U:0U);
    bringup_display_dma.cache_mode=diag->caches&1U;
    unsigned error=dma_lcd_init();
    if (!error) error=board_dma_irq_start();
    if (!error) error=board_lcd_set_rate(HIGH_SCK_HZ);
    if (error) performance_stop(error);
    diag->lcd_hz=spi.job.sck=bringup_display_dma.sck_hz;
    GfxSurface surfaces[2];
    for (unsigned i=0;i<2;++i) {
        memset(buffers[i].before,0x5a,32);
        memset(buffers[i].after,0xa5,32);
        bringup_display_dma.v4.frame_base[i]=(uintptr_t)buffers[i].pixels;
        if (!gfx_surface(&surfaces[i],buffers[i].pixels,DMA_FRAME_BYTES,480,320,240,GFX_RGB565_WIRE,true))
            performance_stop(0x2011);
    }
    if (!gfx_frames_init(&frames,&surfaces[0],&surfaces[1]) || !gfx_dma2d_init(&dma2d,diag->cpu_hz,false))
        performance_stop(0x2012);
    renderer.backend=gfx_dma2d_backend(&dma2d);
    transport=graphics_spi(&spi);
    input_start();
}

void console_platform_publish(void)
{
    diag->guards=1;
    for (unsigned i=0;i<2;++i)
        for (unsigned n=0;n<32;++n)
            if (buffers[i].before[n]!=0x5a || buffers[i].after[n]!=0xa5) {
                diag->guards=0;
                performance_stop(0x2013);
            }
    diag->uptime_ms=system_ms();
    diag->polls=polls;
    diag->missed=missed;
    diag->max_poll_cycles=poll_max;
    uint32_t mask=lock();
    diag->queue_dropped=input.counts.dropped;
    __set_PRIMASK(mask);
    diag->spi_blocks=bringup_display_dma.blocks;
    diag->spi_errors=bringup_display_dma.faults;
    diag->dma2d_jobs=dma2d.completed;
    diag->dma2d_errors=dma2d.errors;
}

void console_storage_publish(void)
{
    diag->sd_errors=storage_sd.failures;
    diag->idma_errors=storage_sd.idma_errors;
    diag->crc_errors=storage_sd.crc_errors;
    diag->sd_timeouts=storage_sd.timeouts;
    diag->recoveries=storage_sd.recovery_count;
    diag->bounce_guard=diag->mounted?storage_sd_guards():0;
    if (diag->mounted && !diag->bounce_guard) performance_stop(0x2014);
}

GfxFrame *console_begin_frame(void) { return gfx_begin(&frames,false); }
bool console_display_busy(void) { return frames.transmitting>=0; }
bool console_render_busy(void) { return pending!=NULL; }

void console_present(GfxFrame *frame)
{
    check(gfx_end(&frames,frame,&renderer));
    if (combined && !(diag->frame_integrity&(1U<<(frame==&frames.frame[1])))) {
        verified=frame;
        expected_hash=high_hash(frame->surface.pixels,DMA_FRAME_BYTES);
        previous_frame=0;
    }
    GfxResult result=gfx_present(&frames,&transport);
    check(result);
    combined_tx=combined && result==GFX_PENDING;
}

void console_display_poll(void)
{
    if (console_display_busy()) {
        GfxResult result=gfx_present_poll(&frames,&transport);
        check(result);
        if (result==GFX_OK) {
            if (combined_tx && combined) {
                uint32_t now=DWT->CYCCNT;
                ++diag->frames;
                if (previous_frame) {
                    frame_cycles+=now-previous_frame;
                    ++diag->intervals;
                }
                previous_frame=now;
            }
            combined_tx=false;
            if (verified) {
                SCB_InvalidateDCache_by_Addr(verified->surface.pixels,DMA_FRAME_BYTES);
                if (high_hash(verified->surface.pixels,DMA_FRAME_BYTES)!=expected_hash)
                    performance_stop(0x2015);
                diag->frame_integrity|=1U<<(verified==&frames.frame[1]);
                verified=NULL;
                previous_frame=0;
            }
        }
    }
    if (pending && !console_display_busy()) {
        GfxResult result=gfx_poll(&renderer);
        check(result);
        if (result==GFX_OK) {
            if (combined) gfx_text(&pending->surface,8,8,"COMBINED LOAD   B: STOP",1,0xffffffffU);
            console_present(pending);
            pending=NULL;
        }
    }
}

void console_dma_banner(GfxFrame *frame, GfxRect rect, uint16_t pixel)
{
    GfxSurface native=frame->surface;
    native.format=GFX_RGB565;
    /* A native RGB565 little-endian fill of swapped words preserves SPI wire order. */
    uint16_t swapped=(uint16_t)((pixel<<8)|(pixel>>8));
    uint32_t argb=0xff000000U|((swapped&0xf800U)<<8)|((swapped&0x07e0U)<<5)|((swapped&31U)<<3);
    GfxOp operation;
    if (!gfx_prepare(&operation,GFX_FILL,&native,rect,NULL,rect,NULL,rect,argb) ||
        gfx_submit(&renderer,&operation)!=GFX_PENDING) performance_stop(0x2016);
    pending=frame;
}

void console_combined_begin(void)
{
    diag->frames=diag->intervals=diag->frame_integrity=diag->pipeline_fps_milli=0;
    previous_frame=0;
    frame_cycles=0;
    combined=true;
}

void console_combined_end(void) { combined=false; }

void console_combined_render(void)
{
    if (frame_cycles)
        diag->pipeline_fps_milli=(uint32_t)((uint64_t)diag->intervals*CONSOLE_CPU_HZ*1000U/frame_cycles);
    if (!combined || pending) return;
    GfxFrame *frame=console_begin_frame();
    if (!frame) return;
    for (unsigned y=0;y<DMA_LCD_H;++y) {
        high_render_row(gfx_native_pixel(&frame->surface,0,y),y,HIGH_ANIMATION,animation);
        if ((y&7U)==7U) console_display_poll();
    }
    ++animation;
    console_dma_banner(frame,(GfxRect){0,0,240,20},0x18c3);
}

void console_observe_overlap(bool *display,bool *render)
{
    if ((SDMMC1->IDMACTRL&SDMMC_IDMA_IDMAEN) && (SDMMC1->STA&SDMMC_STA_DPSMACT)) {
        *display|=(SPI1->CR1&SPI_CR1_CSTART)!=0;
        *render|=(DMA2D->CR&DMA2D_CR_START)!=0;
    }
}

void console_spi_service(bool dma_completed)
{
    /* Neither FIFO prefill phase generates a completion IRQ. Also keep the
       finite tail between DMA TC and EOT/TXC below one tick. Once CSTART is
       set for the next block, return to the task notification wait. */
    uint32_t start=DWT->CYCCNT, blocks=bringup_display_dma.blocks;
    while (console_display_busy() &&
           (dma_hw_prefilling() || spi.job.state==JOB_GUARD ||
            (dma_completed && bringup_display_dma.blocks==blocks)) &&
           DWT->CYCCNT-start<CONSOLE_CPU_HZ/10000U) console_display_poll();
}
