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
#include "xmb_record.h"
#include "xmb_app.h"
#include "media.h"
#include <string.h>

__attribute__((section(".storage_diag"))) volatile ConsoleDiagnostics console_diagnostics;
__attribute__((section(".highspeed_diag"))) volatile HighspeedRecord bringup_display_highspeed;
__attribute__((section(".performance_dma_diag"))) _Alignas(2048) volatile DisplayDmaDiagnostics bringup_display_dma;

__attribute__((section(".xmb_diag"))) volatile XmbRecord xmb_record;
enum { XMB_TX_NONE, XMB_TX_STATIC, XMB_TX_ANIMATED, XMB_TX_NAVIGATION };
static unsigned xmb_pending, xmb_tx;
static bool verified_xmb, xmb_previous_valid;
static uint32_t xmb_previous;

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
static volatile uint32_t polls, missed, poll_max, sd_read_bytes;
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
void console_restart(void) { NVIC_SystemReset(); }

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
uint32_t console_sd_read_bytes(void) { return sd_read_bytes; }

extern uint8_t _game_code_start[], _game_code_end[], _game_data_start[], _game_data_end[];

static void seed_sram(uintptr_t start,uintptr_t end)
{
    /* Seed SRAM ECC before cache line fills or narrow stores. */
    const uint32_t zero=0;
    for (uintptr_t address=start;address<end;address+=8)
        __asm volatile("strd %1, %1, [%0]" :: "r"(address), "r"(zero) : "memory");
    __DSB();
}

static void input_start(void)
{
    input_gpio_init();
    rgb_gpio_init(INPUT_RGB_ACTIVE_LOW);
    if (!input_init(&input,&input_defaults)) performance_stop(0x2010);
    rgb_init(&rgb,rgb_gpio_write,INPUT_RGB_ACTIVE_LOW);
    console_led(0);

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
    xmb_record.magic=XMB_DIAG_MAGIC;
    xmb_record.version=XMB_DIAG_VERSION;
    xmb_record.size=sizeof xmb_record;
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
    uintptr_t wallpaper=(uintptr_t)console_wallpaper_memory();
    seed_sram(wallpaper,wallpaper+XMB_WALL_BYTES+XMB_PHOTO_UNDERLAY_BYTES);
    seed_sram((uintptr_t)_game_code_start,(uintptr_t)_game_code_end);
    seed_sram((uintptr_t)_game_data_start,(uintptr_t)_game_data_end);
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
    sd_read_bytes=(uint32_t)storage_sd.read_bytes;
    diag->sd_errors=storage_sd.failures;
    diag->idma_errors=storage_sd.idma_errors;
    diag->crc_errors=storage_sd.crc_errors;
    diag->sd_timeouts=storage_sd.timeouts;
    diag->recoveries=storage_sd.recovery_count;
    diag->bounce_guard=diag->mounted?storage_sd_guards():0;
    if (diag->mounted && !diag->bounce_guard) performance_stop(0x2014);
}

GfxFrame *console_begin_frame(void) { return gfx_begin(&frames,false); }
GfxFrame *console_preserve_frame(void) { return gfx_begin(&frames,true); }
void console_discard_frame(GfxFrame *frame)
{
    if (frame && frame->owner==GFX_RENDERING && frame!=pending) {
        frame->writable=false;
        frame->owner=GFX_FREE;
    }
}
extern uint8_t _wallpaper_cache[];

uint8_t *console_wallpaper_memory(void)
{
    RCC->AHB2ENR|=RCC_AHB2ENR_SRAM1EN|RCC_AHB2ENR_SRAM2EN;
    (void)RCC->AHB2ENR;
    __DSB();
    return _wallpaper_cache;
}

uint8_t *console_wallpaper_yield(void)
{
    uint8_t *memory=console_wallpaper_memory();
    SCB_CleanInvalidateDCache_by_Addr(memory,XMB_WALL_BYTES+XMB_PHOTO_UNDERLAY_BYTES);
    __DSB();
    return memory;
}

bool console_wallpaper_copy(GfxFrame *frame,const uint8_t *memory)
{
    GfxSurface source;
    GfxOp op;
    GfxRect full={0,0,320,240};
    if (!frame || renderer.pending || memory!=_wallpaper_cache ||
        !gfx_surface(&source,(void *)memory,XMB_WALL_BYTES,480,320,240,GFX_RGB565_WIRE,true) ||
        !gfx_prepare(&op,GFX_COPY,&frame->surface,full,&source,full,NULL,full,0)) return false;
    /* The display SPI DMA may run concurrently. DMA2D's existing DWT
       deadline bounds the wait and the backend handles cache ownership. */
    GfxResult result=gfx_submit(&renderer,&op);
    while (result==GFX_PENDING) result=gfx_poll(&renderer);
    if (result==GFX_BUSY && renderer.pending) check(result);
    if (result!=GFX_OK && !renderer.pending) result=gfx_cpu(&op);
    return result==GFX_OK;
}

bool console_display_busy(void) { return frames.transmitting>=0; }
bool console_render_busy(void) { return pending!=NULL; }

void console_present(GfxFrame *frame)
{
    check(gfx_end(&frames,frame,&renderer));
    unsigned bit=1U<<(frame==&frames.frame[1]);
    if ((xmb_pending && !(xmb_record.integrity&bit)) ||
        (!xmb_pending && combined && !(diag->frame_integrity&bit))) {
        verified=frame;
        verified_xmb=xmb_pending!=XMB_TX_NONE;
        expected_hash=high_hash(frame->surface.pixels,DMA_FRAME_BYTES);
        previous_frame=0;
    }
    GfxResult result=gfx_present(&frames,&transport);
    check(result);
    xmb_tx=result==GFX_PENDING?xmb_pending:XMB_TX_NONE;
    combined_tx=!xmb_pending && combined && result==GFX_PENDING;
}

static void xmb_complete(bool verified_now)
{
    if (!xmb_tx) { xmb_previous_valid=false; return; }
    ++xmb_record.frames;
    if (xmb_tx>=XMB_TX_ANIMATED) {
        ++xmb_record.animated_frames;
        uint32_t now=DWT->CYCCNT;
        uint32_t delta=now-xmb_previous;
        if (xmb_previous_valid && !verified_now) {
            if (!xmb_record.intervals || delta<xmb_record.min_cycles) xmb_record.min_cycles=delta;
            if (delta>xmb_record.max_cycles) xmb_record.max_cycles=delta;
            xmb_record.sum_cycles+=delta;
            ++xmb_record.intervals;
            if (xmb_tx==XMB_TX_NAVIGATION) {
                ++xmb_record.navigation_intervals;
                xmb_record.navigation_sum_cycles+=delta;
            }
        }
        xmb_previous=now;
        xmb_previous_valid=!verified_now;
    } else xmb_previous_valid=false;
    xmb_tx=XMB_TX_NONE;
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
            xmb_complete(verified && verified_xmb);
            if (verified) {
                SCB_InvalidateDCache_by_Addr(verified->surface.pixels,DMA_FRAME_BYTES);
                if (high_hash(verified->surface.pixels,DMA_FRAME_BYTES)!=expected_hash)
                    performance_stop(0x2015);
                if (verified_xmb) xmb_record.integrity|=1U<<(verified==&frames.frame[1]);
                else diag->frame_integrity|=1U<<(verified==&frames.frame[1]);
                verified=NULL;
                previous_frame=0;
            }
        }
    }
    if (pending && !console_display_busy()) {
        GfxResult result=gfx_poll(&renderer);
        check(result);
        if (result==GFX_OK) {
            if (combined && !xmb_pending) gfx_text(&pending->surface,8,8,"COMBINED LOAD   B: STOP",1,0xffffffffU);
            console_present(pending);
            pending=NULL;
            xmb_pending=XMB_TX_NONE;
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

void console_xmb_present(GfxFrame *frame,bool measure,bool navigating,bool mounted,unsigned screen,unsigned discovered,unsigned rejected)
{
    xmb_record.screen=screen;
    xmb_record.catalog_count=discovered;
    xmb_record.catalog_rejected=rejected;
    xmb_pending=navigating?XMB_TX_NAVIGATION:measure?XMB_TX_ANIMATED:XMB_TX_STATIC;
    console_dma_banner(frame,(GfxRect){172,9,5,5},gfx_rgb565(mounted?0xff6be0a0U:0xff718399U));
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
    xmb_app_overlay(&frame->surface);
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
