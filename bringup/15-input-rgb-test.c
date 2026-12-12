#include "input_rgb/record.h"
#include "input_rgb/gpio.h"
#include "graphics_dma2d/transport.h"
#include "graphics_dma2d.h"
#include "display_highspeed/highspeed.h"
#include "performance_clock/performance.h"
#include "platform.h"
#include "rgb.h"

__attribute__((section(".input_diag"))) volatile InputRgbRecord bringup_input_rgb;
__attribute__((section(".highspeed_diag"))) volatile HighspeedRecord bringup_display_highspeed;
__attribute__((section(".performance_dma_diag"))) _Alignas(2048) volatile DisplayDmaDiagnostics bringup_display_dma;

enum { INDIVIDUAL=1, MULTI, HOLD_REPEAT, RGB_TEST, COMBINED };
static const uint16_t combos[]={1U<<BUTTON_UP|1U<<BUTTON_A, 1U<<BUTTON_LEFT|1U<<BUTTON_B,
    1U<<BUTTON_RIGHT|1U<<BUTTON_A|1U<<BUTTON_B, 1U<<BUTTON_L|1U<<BUTTON_R,
    1U<<BUTTON_START|1U<<BUTTON_SELECT, INPUT_MASK};
static const char *const modes[]={"","INDIVIDUAL","MULTI BUTTON","HOLD / REPEAT","RGB OUTPUT","COMBINED LOAD"};
static const char *const keys[]={"UP","DOWN","LEFT","RIGHT","A","B","START","SELECT","L","R"};
static const uint8_t sequence[]={RGB_R,RGB_G,RGB_B,RGB_R|RGB_G,RGB_G|RGB_B,RGB_R|RGB_B,RGB_ALL,0};
static const GfxRect boxes[]={{48,45,42,21},{48,91,42,21},{4,68,42,21},{92,68,42,21},
    {266,51,42,21},{222,76,42,21},{119,109,48,21},{175,109,48,21},{4,33,42,21},{266,27,42,21}};

static struct { _Alignas(32) uint8_t lower[32], pixels[DMA_FRAME_BYTES], upper[32]; } buffers[2];
static GraphicsSpi spi;
static GfxFrames frames;
static GfxTransport transport;
static GfxDma2d dma2d;
static GfxRenderer renderer;
static Input input;
static Rgb rgb;
static volatile bool enable_input;
static struct {
    uint32_t mark, tick, residue, count, max_interval, missed, dequeues;
    uint64_t gpio, irq, rgb, dequeue, elapsed;
} timebase;
static volatile InputRgbRecord *const r=&bringup_input_rgb;
static InputSnapshot state;
static InputEvent last;
static uint32_t totals[4], rgb_index=UINT32_MAX, mode_started, noise_at, rejected_previous[10];
static bool mode_shortcut, have_last;
static uint32_t full_samples, frame_mark;
static uint64_t full_cycles;

void *memcpy(void *d, const void *s, size_t n)
{
    for (size_t i=0;i<n;++i) ((uint8_t *)d)[i]=((const uint8_t *)s)[i];
    return d;
}
void *memset(void *d, int v, size_t n)
{
    for (size_t i=0;i<n;++i) ((uint8_t *)d)[i]=(uint8_t)v;
    return d;
}

void highspeed_trace_setup(uint32_t a,uint32_t b) { (void)a; (void)b; }
void highspeed_trace_complete(uint32_t a) { (void)a; }
void highspeed_trace_start(uint32_t a) { (void)a; }
void highspeed_trace_close(void) {}
void highspeed_record_stop(unsigned error, unsigned exception)
{
    enable_input=false;
    if (!r->error) {
        r->error=error;
        r->first_error_snapshot[0]=exception;
        r->first_error_snapshot[1]=DWT->CYCCNT;
        r->first_error_snapshot[2]=RCC->AHB4ENR;
        if (RCC->AHB4ENR & RCC_AHB4ENR_GPIOCEN) {
            r->first_error_snapshot[3]=GPIOC->IDR;
            r->first_error_snapshot[4]=GPIOC->MODER;
        }
        if (RCC->AHB4ENR & RCC_AHB4ENR_GPIOBEN) {
            r->first_error_snapshot[5]=GPIOB->IDR;
            r->first_error_snapshot[6]=GPIOB->MODER;
        }
        if (RCC->AHB4ENR & RCC_AHB4ENR_GPIOEEN) r->first_error_snapshot[7]=GPIOE->ODR;
        r->first_error_snapshot[8]=bringup_display_dma.snapshot.spi_sr;
        r->first_error_snapshot[9]=bringup_display_dma.snapshot.dma_lisr;
        r->first_error_snapshot[10]=dma2d.fault.isr;
        r->first_error_snapshot[11]=spi.job.state;
    }
    r->spi_errors=bringup_display_dma.faults;
    r->dma2d_errors=dma2d.errors;
    r->status=3;
}
static _Noreturn void fail(unsigned error)
{
    ++r->graphics_errors;
    if (spi.job.state != JOB_IDLE && spi.job.state != JOB_FAILED) (void)dma_hw_abort(error);
    performance_stop(error);
}
static uint32_t cycles(void) { return DWT->CYCCNT; }
static uint32_t lock(void) { uint32_t p=__get_PRIMASK(); __disable_irq(); __DMB(); return p; }
static void unlock(uint32_t p) { __DMB(); __set_PRIMASK(p); }

static void sample_interrupt(void)
{
    if (!enable_input) return;
    uint32_t start=cycles(), interval=start-timebase.mark;
    timebase.mark=start;
    if (timebase.count) {
        timebase.elapsed+=interval;
        if (interval>timebase.max_interval) timebase.max_interval=interval;
    }
    uint32_t span=interval%480000U+timebase.residue;
    uint32_t steps=interval/480000U+span/480000U;
    timebase.residue=span%480000U;
    /* The first IRQ is one tick after the counter was armed. Thereafter the
       hardware pending bit can coalesce ticks. Keep the clock elapsed-based. */
    if (!timebase.count && !steps) { steps=1; timebase.residue=0; }
    timebase.tick+=steps;
    if (steps>1) timebase.missed+=steps-1;
    uint32_t mark=cycles();
    uint16_t raw=input_gpio_sample();
    timebase.gpio+=cycles()-mark;
    if (input_update(&input,raw,timebase.tick)) ++timebase.count;
    mark=cycles();
    rgb_update(&rgb,timebase.tick);
    timebase.rgb+=cycles()-mark;
    timebase.irq+=cycles()-start;
}

static void start_input(void)
{
    input_gpio_init();
    r->syscfg_pmcr=SYSCFG->PMCR;
    rgb_gpio_init(INPUT_RGB_ACTIVE_LOW);
    if (!input_init(&input,&input_defaults)) fail(0x150);
    input.cycles=cycles;
    rgb_init(&rgb,rgb_gpio_write,INPUT_RGB_ACTIVE_LOW);
    volatile uint32_t *vector=(volatile uint32_t *)SCB->VTOR+15;
    *vector=(uintptr_t)sample_interrupt;
    SCB_CleanDCache_by_Addr((void *)vector,sizeof *vector);
    __DSB(); __ISB();
    NVIC_SetPriority(SysTick_IRQn,6);
    SCB->ICSR=SCB_ICSR_PENDSTCLR_Msk;
    SysTick->CTRL=0;
    SysTick->LOAD=479999U;
    SysTick->VAL=0;
    timebase.mark=cycles();
    timebase.residue=240000U;
    enable_input=true;
    SysTick->CTRL=SysTick_CTRL_CLKSOURCE_Msk|SysTick_CTRL_TICKINT_Msk|SysTick_CTRL_ENABLE_Msk;
}

static void mode_set(unsigned mode,uint32_t now)
{
    r->stage=mode;
    mode_started=now;
    rgb_index=UINT32_MAX;
    frame_mark=0;
    uint32_t p=lock();
    (void)rgb_pattern(&rgb,RGB_STATUS,mode==COMBINED?RGB_G:RGB_B,0,1000,180,now);
    unlock(p);
}

static void pull_input(void)
{
    uint32_t p=lock();
    state=input_snapshot(&input);
    unlock(p);
    for (unsigned i=0;i<16;++i) {
        InputEvent event;
        p=lock();
        uint32_t mark=cycles();
        bool got=input_poll_event(&input,&event);
        if (got) {
            timebase.dequeue+=cycles()-mark;
            ++timebase.dequeues;
        }
        unlock(p);
        if (!got) break;
        last=event; have_last=true;
        if (event.type==BUTTON_PRESS && r->stage==RGB_TEST && event.button==BUTTON_A && rgb_index<8)
            r->rgb_confirmed_mask|=1U<<rgb_index;
    }
    if (r->stage==MULTI)
        for (unsigned i=0;i<sizeof combos/sizeof *combos;++i)
            if (state.stable==combos[i]) r->combinations|=1U<<i;
}

static void housekeeping(void)
{
    uint32_t now=state.timestamp;
    bool chord=state.stable==(1U<<BUTTON_START|1U<<BUTTON_SELECT);
    uint32_t p=lock();
    uint32_t start=input.pressed_at[BUTTON_START], select=input.pressed_at[BUTTON_SELECT];
    unlock(p);
    if (!chord) mode_shortcut=false;
    bool next=chord && !mode_shortcut && now-start>=1600U && now-select>=1600U;
    if (next || now-mode_started>=35000U) {
        if (next) mode_shortcut=true;
        mode_set(r->stage==COMBINED?INDIVIDUAL:r->stage+1U,now);
    }
    if (r->stage==RGB_TEST) {
        unsigned index=((now-mode_started)/1400U)%8U;
        if (index!=rgb_index) {
            rgb_index=index;
            unsigned value=sequence[index];
            p=lock();
            rgb_set_color(&rgb,value&RGB_R,value&RGB_G,value&RGB_B);
            unlock(p);
            r->rgb_tested_mask|=1U<<index;
        }
    }
}

static void publish(void)
{
    InputCounters c;
    uint32_t p=lock();
    c=input.counts;
    const uint64_t elapsed=timebase.elapsed, main_cycles=timebase.irq;
    const uint64_t gpio=timebase.gpio, led=timebase.rgb, deq=timebase.dequeue;
    const uint64_t debounce=input.debounce_cycles, events=input.event_cycles, queue=input.queue_cycles;
    const uint32_t count=timebase.count, maximum=timebase.max_interval, missed=timebase.missed, dequeues=timebase.dequeues;
    const unsigned color=rgb.current, mode=rgb.mode;
    unlock(p);
    r->raw_mask=state.raw; r->stable_mask=state.stable;
    r->pressed_mask=state.pressed; r->released_mask=state.released; r->held_mask=state.held;
    totals[0]=totals[1]=totals[2]=totals[3]=0;
    bool noise=state.timestamp-noise_at>=1000U;
    if (noise) { r->noisy_mask=0; noise_at=state.timestamp; }
    for (unsigned i=0;i<10;++i) {
        r->press_count[i]=c.press[i]; r->release_count[i]=c.release[i];
        r->hold_count[i]=c.hold[i]; r->repeat_count[i]=c.repeat[i];
        totals[0]+=c.press[i]; totals[1]+=c.release[i]; totals[2]+=c.hold[i]; totals[3]+=c.repeat[i];
        r->max_hold_ms[i]=c.max_hold[i]; r->raw_transition_count[i]=c.transitions[i];
        r->debounce_rejected_count[i]=c.rejected[i];
        if (c.press[i] && c.release[i]) r->tested_buttons_mask|=1U<<i;
        if (noise) {
            if (c.rejected[i]-rejected_previous[i]>=8U) r->noisy_mask|=1U<<i;
            rejected_previous[i]=c.rejected[i];
        }
    }
    r->last_event=have_last ? (uint32_t)last.type<<8|last.button : UINT32_MAX;
    r->last_timestamp=last.timestamp; r->last_held_ms=last.held_ms;
    r->max_simultaneous_buttons=c.maximum_simultaneous; r->queue_high_watermark=c.high_water;
    r->queue_overflows=c.overflows; r->dropped_events=c.dropped;
    r->polling_count=count; r->polling_missed=missed; r->polling_max_interval=maximum;
    r->debounce_max_ms=c.debounce_max_ms;
    if (count) {
        r->polling_mean_cycles=main_cycles/count;
        r->gpio_mean_cycles=gpio/count; r->rgb_mean_cycles=led/count;
        r->debounce_mean_cycles=debounce/count; r->event_mean_cycles=events/count;
    }
    if (elapsed && count>1U) r->polling_hz_milli=(uint64_t)(count-1U)*480000000000ULL/elapsed;
    const uint64_t enqueues=(uint64_t)totals[0]+totals[1]+totals[2]+totals[3];
    if (enqueues) r->enqueue_mean_cycles=queue/enqueues;
    if (dequeues) r->dequeue_mean_cycles=deq/dequeues;
    r->rgb_current_state=color; r->rgb_mode=mode;
    r->dma2d_errors=dma2d.errors; r->spi_errors=bringup_display_dma.faults;
    if (full_samples) r->full_mean_cycles=full_cycles/full_samples;
    if (full_cycles) r->full_pipeline_fps_milli=(uint64_t)full_samples*480000000000ULL/full_cycles;
}

static const uint32_t panel=0xff132238U, ink=0xffe4f2ffU;
static void digits(char **s,uint32_t value,unsigned base)
{
    char reverse[12];
    unsigned n=0;
    do { unsigned digit=value%base; reverse[n++]=(char)(digit<10?'0'+digit:'A'+digit-10); value/=base; } while (value);
    while(n) *(*s)++=reverse[--n];
    **s=0;
}
static void append(char **s,const char *text)
{
    while (*text) *(*s)++=*text++;
    **s=0;
}
static void pair(GfxSurface *s,int y,const char *a,uint32_t v,const char *b,uint32_t w,unsigned base)
{
    char buffer[40], *p=buffer;
    append(&p,a); digits(&p,v,base); append(&p,b); digits(&p,w,base);
    gfx_text(s,8,y,buffer,1,ink);
}
static void event_line(GfxSurface *s,int y)
{
    static const char *const labels[]={"PRESS","RELEASE","HOLD","REPEAT"};
    char buffer[40],*p=buffer;
    append(&p,"EVENT ");
    if (have_last) {
        append(&p,keys[last.button]); append(&p," "); append(&p,labels[last.type]);
        append(&p," "); digits(&p,last.held_ms,10U); append(&p," ms");
    } else append(&p,"--");
    gfx_text(s,8,y,buffer,1,ink);
}
static uint8_t tile_state(unsigned n)
{
    unsigned bit=1U<<n;
    if (r->noisy_mask&bit) return 3;
    if (state.held&bit) return 2;
    if (state.stable&bit) return 1;
    return r->tested_buttons_mask&bit ? 4 : 0;
}
static void draw_tile(GfxSurface *s,unsigned n,uint8_t value)
{
    static const uint32_t colors[]={0xff243a59,0xff168445,0xff235dd0,0xffa53b32,0xff285653};
    gfx_rect(s,boxes[n],colors[value],true);
    gfx_text(s,boxes[n].x+3,boxes[n].y+6,keys[n],1,ink);
}
static void summary(GfxSurface *s)
{
    static const char *const led_mode[]={"STATIC","BLINK","STATUS"};
    pair(s,146,"RAW ",state.raw,"  STABLE ",state.stable,16);
    event_line(s,158);
    pair(s,170,"PRESS ",totals[0],"  RELEASE ",totals[1],10);
    pair(s,182,"HOLD ",totals[2],"  REPEAT ",totals[3],10);
    pair(s,194,"OVERFLOW ",r->queue_overflows,"  DROP ",r->dropped_events,10);
    char line[40],*p=line;
    append(&p,"RGB "); append(&p,led_mode[r->rgb_mode]); append(&p," "); digits(&p,r->rgb_current_state,10);
    append(&p,"  FULL FPS "); digits(&p,r->full_pipeline_fps_milli/1000U,10);
    gfx_text(s,8,206,line,1,ink);
    pair(s,218,"TEST ",r->stage==RGB_TEST?r->rgb_tested_mask:r->tested_buttons_mask,
         r->stage==RGB_TEST ? "  A OK " : "  COMBO ",
         r->stage==RGB_TEST?r->rgb_confirmed_mask:r->combinations,16);
}

typedef struct {
    uint32_t raw,stable,event,held,totals[4],overflow,dropped,rgb,mode,fps,test,combo;
} UiSummary;
static UiSummary last_summary;
static uint8_t drawn[10];
static unsigned shown_mode;
static bool summary_changed(void)
{
    UiSummary current={state.raw,state.stable,r->last_event,last.held_ms,{totals[0],totals[1],totals[2],totals[3]},
        r->queue_overflows,r->dropped_events,r->rgb_current_state,r->rgb_mode,r->full_pipeline_fps_milli/1000U,
        r->stage==RGB_TEST?r->rgb_tested_mask:r->tested_buttons_mask,
        r->stage==RGB_TEST?r->rgb_confirmed_mask:r->combinations};
    const uint8_t *a=(const uint8_t *)&current,*b=(const uint8_t *)&last_summary;
    for (unsigned i=0;i<sizeof current;++i) if (a[i]!=b[i]) { last_summary=current; return true; }
    return false;
}
static GfxFrame *draw_ui(void)
{
    bool redraw=shown_mode!=r->stage, detail=summary_changed(), tile=false;
    for (unsigned i=0;i<10;++i) if (drawn[i]!=tile_state(i)) tile=true;
    if (!redraw && !detail && !tile) return NULL;
    GfxFrame *f=gfx_begin(&frames,!redraw);
    if (!f) { shown_mode=0; return NULL; }
    GfxSurface *s=&f->surface;
    if (redraw) {
        gfx_clear(s,panel);
        gfx_rect(s,(GfxRect){2,25,316,111},0xff6a7990,false);
        gfx_text(s,8,6,modes[r->stage],2,ink);
        shown_mode=r->stage;
    }
    for (unsigned i=0;i<10;++i) {
        uint8_t value=tile_state(i);
        if (redraw || value!=drawn[i]) {
            draw_tile(s,i,value);
            gfx_dirty_add(&f->dirty,s,boxes[i]);
        }
        drawn[i]=value;
    }
    if (redraw || detail) {
        GfxRect area={5,141,310,91};
        gfx_rect(s,area,panel,true);
        summary(s);
        gfx_dirty_add(&f->dirty,s,area);
    }
    return f;
}
static bool guards(void)
{
    for (unsigned b=0;b<2;++b)
        for (unsigned i=0;i<32;++i)
            if (buffers[b].lower[i]!=0x5a || buffers[b].upper[i]!=0xa5) return false;
    return true;
}

static struct {
    GfxFrame *frame;
    uint32_t hash;
    unsigned checked;
    bool full, verify;
} display;

static void service_display(void)
{
    if (frames.transmitting<0) return;
    GfxResult result=gfx_present_poll(&frames,&transport);
    if (result==GFX_PENDING) return;
    if (result!=GFX_OK) fail(spi.job.error ? spi.job.error : result);
    ++r->frames;
    uint32_t stop=cycles();
    if (display.full && r->stage==COMBINED) {
        ++r->full_frames;
        if (frame_mark) { full_cycles+=stop-frame_mark; ++full_samples; }
        frame_mark=stop;
    }
    if (display.verify) {
        SCB_InvalidateDCache_by_Addr(display.frame->surface.pixels,DMA_FRAME_BYTES);
        if (high_hash(display.frame->surface.pixels,DMA_FRAME_BYTES)!=display.hash) fail(DMA_INTEGRITY);
        display.checked|=1U<<(display.frame==&frames.frame[1]);
        display.verify=false;
        frame_mark=0;
        r->frame_integrity=display.checked;
    }
    display.frame=NULL;
}

void bringup_main(void)
{
    bringup_platform_init();
    bringup_led_init();
    r->magic=INPUT15_MAGIC; r->version=1; r->size=sizeof *r; r->status=1;
    r->rgb_active_low=INPUT_RGB_ACTIVE_LOW;
    performance_begin();
    bringup_display_dma.magic=0x4c444d31U; bringup_display_dma.version=4;
    bringup_display_dma.early.dbgmcu_idcode=bringup_device_id;
    bringup_display_dma.v4.profile=DISPLAY_DMA_PROFILE;
    bringup_display_dma.cpu_hz=HSI_HZ;
    if (!board_lcd_prepare_counter() || board_lcd_gpio_init()) fail(DMA_SETUP);
    r->cpu=spi.job.core_hz=board_dma_clock_init();
    if (!spi.job.core_hz) fail(DMA_CLOCK);
    bringup_display_dma.cpu_hz=spi.job.core_hz;
    performance_enable_caches();
    unsigned err=dma_lcd_init();
    if (!err) err=board_dma_irq_start();
    if (!err) err=board_lcd_set_rate(HIGH_SCK_HZ);
    if (err) fail(err);
    r->spi_hz=spi.job.sck=bringup_display_dma.sck_hz;
    GfxSurface a,b;
    if (!gfx_surface(&a,buffers[0].pixels,DMA_FRAME_BYTES,480,320,240,GFX_RGB565_WIRE,true) ||
        !gfx_surface(&b,buffers[1].pixels,DMA_FRAME_BYTES,480,320,240,GFX_RGB565_WIRE,true) ||
        !gfx_frames_init(&frames,&a,&b) || !gfx_dma2d_init(&dma2d,spi.job.core_hz,false)) fail(0x151);
    for (unsigned i=0;i<2;++i) {
        memset(buffers[i].lower,0x5a,32); memset(buffers[i].upper,0xa5,32);
        bringup_display_dma.v4.frame_base[i]=(uintptr_t)buffers[i].pixels;
    }
    renderer.backend=gfx_dma2d_backend(&dma2d);
    transport=graphics_spi(&spi);
    start_input();
    mode_set(INDIVIDUAL,0);
    uint32_t published=0, drawn_at=UINT32_MAX-100U, animation=0;
    bool waiting_full=false;
    GfxFrame *rendering=NULL, *waiting=NULL;
    for (;;) {
        pull_input();
        housekeeping();
        uint32_t now=state.timestamp;
        if (now-published>=50U) {
            publish();
            published=now;
            if (!guards()) fail(DMA_INTEGRITY);
        }
        service_display();
        if (rendering) {
            GfxResult result=gfx_poll(&renderer);
            if (result==GFX_OK) {
                gfx_text(&rendering->surface,8,8,"INPUT + DMA2D + SPI",1,ink);
                pair(&rendering->surface,21,"INPUT ",state.stable,"  FPS ",r->full_pipeline_fps_milli/1000U,10U);
                if (gfx_end(&frames,rendering,&renderer)!=GFX_OK) fail(0x152);
                waiting=rendering; waiting_full=true; rendering=NULL;
            } else if (result!=GFX_PENDING) fail(result);
        }
        if (!display.frame && waiting) {
            if (waiting_full && display.checked!=3U && !(display.checked&(1U<<(waiting==&frames.frame[1])))) {
                display.hash=high_hash(waiting->surface.pixels,DMA_FRAME_BYTES);
                display.verify=true;
                frame_mark=0;
            }
            GfxResult result=gfx_present(&frames,&transport);
            if (result!=GFX_PENDING && result!=GFX_OK) fail(spi.job.error ? spi.job.error : result);
            if (!waiting->dirty.full) ++r->dirty_presents;
            display.full=waiting_full;
            display.frame=result==GFX_PENDING ? waiting : NULL;
            waiting=NULL;
        }
        if (waiting || rendering) continue;
        if (r->stage==COMBINED) {
            shown_mode=0;
            GfxFrame *f=gfx_begin(&frames,false);
            if (!f) continue;
            for (unsigned y=0;y<DMA_LCD_H;++y) {
                high_render_row(gfx_native_pixel(&f->surface,0,y),y,HIGH_ANIMATION,animation);
                if ((y&7U)==7U) service_display();
            }
            ++animation;
            /* Native RGB565 tile in the framebuffer is already in wire order.
               R2M constant writes native byte order, so pre-swap the packed
               color and use an LE descriptor for this operation only. */
            GfxSurface wire=f->surface, native=wire;
            native.format=GFX_RGB565;
            uint16_t packed=gfx_rgb565(0xff162840U);
            uint16_t swapped=(uint16_t)((packed>>8)|(packed<<8));
            uint32_t color=0xff000000U|((swapped&0xf800U)<<8)|((swapped&0x07e0U)<<5)|((swapped&31U)<<3);
            GfxRect banner={0,0,208,32};
            GfxOp op;
            if (!gfx_prepare(&op,GFX_FILL,&native,banner,0,banner,0,banner,color) ||
                gfx_submit(&renderer,&op)!=GFX_PENDING) fail(0x153);
            rendering=f;
        } else if (!display.frame && now-drawn_at>=33U) {
            drawn_at=now;
            GfxFrame *f=draw_ui();
            if (!f) continue;
            if (gfx_end(&frames,f,&renderer)!=GFX_OK) fail(0x154);
            waiting=f; waiting_full=false;
        }
    }
}
