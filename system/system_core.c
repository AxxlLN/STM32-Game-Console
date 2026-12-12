#include "system_core.h"
#include "record.h"
#include "battery.h"
#include "../firmware/platform.h"
#include "../bringup/platform.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#include <string.h>

#define SYS_RAM __attribute__((section(".rtos_ram"))) _Alignas(8)
enum { INPUT_WORDS=384, GRAPHICS_WORDS=2048, STORAGE_WORDS=1536, SYSTEM_WORDS=512, IDLE_WORDS=configMINIMAL_STACK_SIZE };
enum { INPUT_EVENTS=64 };
__attribute__((section(".rtos_diag"))) volatile SystemRecord system_record;

static SYS_RAM StackType_t input_stack[INPUT_WORDS], graphics_stack[GRAPHICS_WORDS],
    storage_stack[STORAGE_WORDS], system_stack[SYSTEM_WORDS], idle_stack[IDLE_WORDS];
static SYS_RAM StaticTask_t tcbs[SYS_TASK_COUNT];
static SYS_RAM StaticQueue_t input_queue_control;
static SYS_RAM uint8_t input_events[INPUT_EVENTS*sizeof(InputEvent)];
static TaskHandle_t tasks[SYS_TASK_COUNT];
static QueueHandle_t input_queue;
static volatile bool running;
static volatile uint32_t led_color=BATTERY_RGB_AUTO;
extern uint32_t _rtos_ram_start, _rtos_ram_end;
extern volatile uint32_t _stack_bottom[];
#define MSP_GUARD UINT32_C(0x4d535019)
extern void vPortSVCHandler(void), xPortPendSVHandler(void), xPortSysTickHandler(void);

void system_task_count(unsigned task) { ++system_record.executions[task]; }
bool system_is_running(void) { return running; }
uint32_t system_ms(void) { return running?(uint32_t)xTaskGetTickCount():0U; }
void system_led(unsigned color) { led_color=color&RGB_ALL; }
void system_led_restore(void) { led_color=BATTERY_RGB_AUTO; }

void system_early_init(void)
{
    system_record.magic=SYSTEM_RECORD_MAGIC;
    system_record.version=SYSTEM_RECORD_VERSION;
    system_record.size=sizeof system_record;
    system_record.cpuid=SCB->CPUID;
}

void system_fault_capture(unsigned fault)
{
    system_record.fault=fault;
    system_record.ipsr=__get_IPSR();
    system_record.cfsr=SCB->CFSR;
    system_record.hfsr=SCB->HFSR;
    system_record.mmfar=SCB->MMFAR;
    system_record.bfar=SCB->BFAR;
    system_record.shcsr=SCB->SHCSR;
    system_record.msp=__get_MSP();
    system_record.psp=__get_PSP();
    __DSB();
}

static void copy_diagnostic(volatile char *to, unsigned capacity, const char *from)
{
    unsigned i=0;
    for (; i+1U<capacity && from[i]; ++i) to[i]=from[i];
    to[i]=0;
}

void system_assertion(const char *file,unsigned line)
{
    __disable_irq();
    system_record.assertion_line=line;
    const char *name=strrchr(file,'/');
    copy_diagnostic(system_record.assert_file,sizeof system_record.assert_file,name?name+1:file);
    console_fault(0x1901);
}

void vApplicationStackOverflowHook(TaskHandle_t unused,char *name)
{
    (void)unused;
    __disable_irq();
    ++system_record.stack_overflows;
    copy_diagnostic(system_record.overflow_task,sizeof system_record.overflow_task,name);
    console_fault(0x1902);
}

void vApplicationGetIdleTaskMemory(StaticTask_t **tcb, StackType_t **stack, configSTACK_DEPTH_TYPE *words)
{
    *tcb=&tcbs[SYS_IDLE];
    *stack=idle_stack;
    *words=IDLE_WORDS;
}

void vApplicationIdleHook(void)
{
    /* Keep D1 awake so SWD can examine the core after a cold boot. */
    ++system_record.idle_entries;
    if (!tasks[SYS_IDLE]) tasks[SYS_IDLE]=xTaskGetCurrentTaskHandle();
}

void system_graphics_signal(unsigned flags)
{
    if (running) (void)xTaskNotify(tasks[SYS_GRAPHICS],flags,eSetBits);
}

uint32_t system_graphics_wait(uint32_t ticks)
{
    uint32_t flags=0;
    (void)xTaskNotifyWait(0,UINT32_MAX,&flags,ticks);
    return flags;
}

static void signal_irq(unsigned task,unsigned flags)
{
    if (!running) return;
    BaseType_t wake=pdFALSE;
    (void)xTaskNotifyFromISR(tasks[task],flags,eSetBits,&wake);
    portYIELD_FROM_ISR(wake);
}

void system_spi_irq(void) { signal_irq(SYS_GRAPHICS,SYS_WAKE_SPI); }
void system_dma2d_irq(void) { signal_irq(SYS_GRAPHICS,SYS_WAKE_DMA2D); }
void system_sd_irq(void) { signal_irq(SYS_STORAGE,1U); }

void system_storage_wait(void)
{
    /* IDMA flag is still owned by the driver. Notifications only make polling
       runnable, including the race where completion precedes the wait. */
    (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
}

void system_delay_ms(uint32_t duration)
{
    vTaskDelay(pdMS_TO_TICKS(duration)+1U);
}

bool system_input_receive(InputEvent *event)
{
    return xQueueReceive(input_queue,event,0)==pdPASS;
}

static void input_task(void *unused)
{
    (void)unused;
    running=true;
    TickType_t stamp=xTaskGetTickCount();
    uint32_t start=console_cycles(), samples=0;
    for (;;) {
        (void)xTaskDelayUntil(&stamp,1);
        TickType_t now=xTaskGetTickCount();
        uint32_t skipped=now-stamp;
        stamp=now;
        console_input_sample((uint32_t)now,skipped);
        system_task_count(SYS_INPUT);
        InputEvent event;
        bool wake=false;
        while (console_event(&event)) {
            if (xQueueSend(input_queue,&event,0)!=pdPASS) ++system_record.input_queue_overflow;
            else wake=true;
        }
        UBaseType_t depth=uxQueueMessagesWaiting(input_queue);
        if (depth>system_record.input_queue_max) system_record.input_queue_max=depth;
        if (wake) system_graphics_signal(SYS_WAKE_INPUT);
        if (++samples==1000U) {
            uint32_t elapsed=console_cycles()-start;
            if (elapsed) system_record.input_hz_milli=(uint32_t)(UINT64_C(480000000000000)/elapsed);
            start=console_cycles();
            samples=0;
        }
    }
}

void system_fpu_probe(unsigned task,uint32_t bits)
{
    uint32_t observed;
    __asm volatile ("vmov s16,%0" :: "r"(bits) : "s16");
    vTaskDelay(2);
    __asm volatile ("vmov %0,s16" : "=r"(observed));
    if (observed!=bits) system_assertion(__FILE__,__LINE__);
    taskENTER_CRITICAL();
    system_record.fpu_mask|=1U<<task;
    taskEXIT_CRITICAL();
}

static void status_task(void *unused)
{
    (void)unused;
    system_fpu_probe(SYS_SYSTEM,0x40490fdbU);
    uint32_t last_status=system_ms()-100U;
    for (;;) {
        uint32_t now=system_ms();
        unsigned color=battery_service_step(now,led_color);
        static unsigned applied=UINT32_MAX;
        if (color!=applied) { console_led(color); applied=color; }
        if (now-last_status<100U) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        last_status=now;
        system_task_count(SYS_SYSTEM);
        system_record.scheduler=(uint32_t)xTaskGetSchedulerState();
        system_record.uptime=system_ms();
        system_record.tasks=uxTaskGetNumberOfTasks();
        system_record.polls=console_poll_count();
        system_record.missed=console_diagnostics.missed;
        system_record.poll_max_cycles=console_poll_max();
        system_record.input_drops=console_diagnostics.queue_dropped;
        system_record.pipeline_fps_milli=console_diagnostics.pipeline_fps_milli;
        system_record.frames=console_diagnostics.frames;
        system_record.spi_blocks=console_diagnostics.spi_blocks;
        system_record.dma2d_jobs=console_diagnostics.dma2d_jobs;
        system_record.read_bps=console_diagnostics.read_bps;
        system_record.combined_bps=console_diagnostics.combined_bps;
        system_record.spi_errors=console_diagnostics.spi_errors;
        system_record.dma2d_errors=console_diagnostics.dma2d_errors;
        system_record.sd_errors=console_diagnostics.sd_errors;
        system_record.idma_errors=console_diagnostics.idma_errors;
        system_record.crc_errors=console_diagnostics.crc_errors;
        system_record.sd_timeouts=console_diagnostics.sd_timeouts;
        system_record.storage_status=console_diagnostics.storage_result;
        system_record.frame_guards=console_diagnostics.guards;
        system_record.storage_guards=console_diagnostics.bounce_guard;
        system_record.frame_integrity=console_diagnostics.frame_integrity;
        system_record.msp_guard=1;
        for (unsigned i=0;i<8;++i) {
            if (_stack_bottom[i]!=MSP_GUARD) {
                system_record.msp_guard=0;
                console_fault(0x1904);
            }
        }
        for (unsigned i=0;i<SYS_TASK_COUNT;++i)
            if (tasks[i]) system_record.high_water[i]=uxTaskGetStackHighWaterMark(tasks[i]);
        system_record.executions[SYS_IDLE]=system_record.idle_entries;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

_Noreturn void system_start(void)
{
    __disable_irq();
    /* The shared ARMv7E-M port is for later M7 revisions, including the
       board's r1p1. r0p0/r0p1 require the upstream erratum-specific port. */
    configASSERT(((SCB->CPUID>>4)&0xfffU)==0xc27U && ((SCB->CPUID>>20)&15U)>=1U);
    /* DTCM is CPU-only. Use aligned word stores before byte-wise stack fill. */
    SCB->DTCMCR|=SCB_DTCMCR_EN_Msk|SCB_DTCMCR_RMW_Msk;
    __DSB();
    __ISB();
    for (uintptr_t p=(uintptr_t)&_rtos_ram_start; p<(uintptr_t)&_rtos_ram_end; p+=4U)
        *(volatile uint32_t *)p=0;

    for (unsigned i=0;i<8;++i) _stack_bottom[i]=MSP_GUARD;
    system_record.msp_guard=1;

    SysTick->CTRL=0;
    SCB->ICSR=SCB_ICSR_PENDSTCLR_Msk|SCB_ICSR_PENDSVCLR_Msk;
    NVIC_SetPriorityGrouping(0);
    _Static_assert(configPRIO_BITS==__NVIC_PRIO_BITS,"NVIC priority width");
    configASSERT(NVIC_GetPriority(DMA1_Stream0_IRQn)>=5 &&
                 NVIC_GetPriority(DMA2D_IRQn)>=5);
    uint32_t *vectors=(uint32_t *)SCB->VTOR;
    vectors[11]=(uintptr_t)vPortSVCHandler;
    vectors[14]=(uintptr_t)xPortPendSVHandler;
    vectors[15]=(uintptr_t)xPortSysTickHandler;
    SCB_CleanDCache_by_Addr(vectors,16U*sizeof *vectors);
    __DSB();
    __ISB();

    system_record.cpu_hz=console_diagnostics.cpu_hz;
    system_record.vtor=SCB->VTOR;
    system_record.prigroup=NVIC_GetPriorityGrouping();
    system_record.basepri_limit=configMAX_SYSCALL_INTERRUPT_PRIORITY;

    input_queue=xQueueCreateStatic(INPUT_EVENTS,sizeof(InputEvent),input_events,&input_queue_control);
    configASSERT(input_queue);
    system_storage_init();
    const struct {
        void (*entry)(void *);
        StackType_t *stack;
        const char *name;
        unsigned priority, words;
    } specs[]={
        {input_task,input_stack,"Input",SYS_INPUT_PRIORITY,INPUT_WORDS},
        {system_graphics_task,graphics_stack,"Graphics",SYS_GRAPHICS_PRIORITY,GRAPHICS_WORDS},
        {system_storage_task,storage_stack,"Storage",SYS_STORAGE_PRIORITY,STORAGE_WORDS},
        {status_task,system_stack,"System",SYS_SYSTEM_PRIORITY,SYSTEM_WORDS},
    };
    for (unsigned i=0;i<SYS_IDLE;++i) {
        tasks[i]=xTaskCreateStatic(specs[i].entry,specs[i].name,specs[i].words,NULL,specs[i].priority,
                                  specs[i].stack,&tcbs[i]);
        configASSERT(tasks[i]);
        system_record.stack_words[i]=specs[i].words;
        system_record.priorities[i]=specs[i].priority;
    }
    system_record.stack_words[SYS_IDLE]=IDLE_WORDS;
    vTaskStartScheduler();
    console_fault(0x1903);
    for (;;) {}
}
