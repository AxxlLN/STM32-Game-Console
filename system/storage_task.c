#include "system_core.h"
#include "record.h"
#include "read_policy.h"
#include "xmb_storage.h"
#include "../game/internal.h"
#include "../firmware/platform.h"
#include "../firmware/storage_diagnostics.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include <string.h>

#define SYS_RAM __attribute__((section(".rtos_ram"))) _Alignas(8)
enum { COMMANDS=8, RESOURCE_READ=SYS_STOP+1, XMB_REQUEST, GAME_REQUEST };
enum { READ_FREE, READ_QUEUED, READ_READY };
static SYS_RAM StaticQueue_t requests_control, view_control;
static SYS_RAM uint8_t requests_data[COMMANDS], view_data[sizeof(SystemStorageView)];
static SYS_RAM SystemStorageView published_view;
static SYS_RAM uint8_t read_bytes[SYS_STORAGE_BYTES];
static SYS_RAM SystemReadRequest read_request;
static SYS_RAM SystemReadResult read_result;
static QueueHandle_t requests, views;
static volatile unsigned read_state;
static SYS_RAM XmbStorageRequest xmb_request;
static SYS_RAM XmbStorageReply xmb_reply;
static volatile unsigned xmb_state;

void system_storage_init(void)
{
    requests=xQueueCreateStatic(COMMANDS,sizeof(uint8_t),requests_data,&requests_control);
    views=xQueueCreateStatic(1,sizeof(SystemStorageView),view_data,&view_control);
    configASSERT(requests && views);
}

static bool enqueue(unsigned code)
{
    uint8_t command=(uint8_t)code;
    /* Measure actual high-water even if a future producer has lower priority. */
    taskENTER_CRITICAL();
    BaseType_t sent=xQueueSend(requests,&command,0);
    if (sent==pdPASS) {
        UBaseType_t depth=uxQueueMessagesWaiting(requests);
        if (depth>system_record.storage_queue_max) system_record.storage_queue_max=depth;
    } else ++system_record.storage_queue_overflow;
    taskEXIT_CRITICAL();
    return sent==pdPASS;
}

bool system_game_enqueue(void) { return enqueue(GAME_REQUEST); }

bool system_storage_command(SystemStorageCommand command)
{
    return (unsigned)command<=SYS_STOP && enqueue(command);
}

bool system_storage_view(SystemStorageView *view)
{
    return view && xQueueReceive(views,view,0)==pdPASS;
}

bool system_read_submit(const SystemReadRequest *request)
{
    if (!system_read_valid(request)) return false;
    taskENTER_CRITICAL();
    if (read_state!=READ_FREE) {
        taskEXIT_CRITICAL();
        return false;
    }
    read_state=READ_QUEUED;
    taskEXIT_CRITICAL();
    read_request=*request; /* The service cannot see it until the queue send. */
    if (enqueue(RESOURCE_READ)) return true;
    taskENTER_CRITICAL();
    read_state=READ_FREE;
    taskEXIT_CRITICAL();
    return false;
}

bool system_read_take(SystemReadResult *result,void *buffer,uint32_t capacity)
{
    if (!result) return false;
    taskENTER_CRITICAL();
    bool ready=read_state==READ_READY;
    taskEXIT_CRITICAL();
    if (!ready || !system_read_fits(&read_result,buffer,capacity)) return false;
    *result=read_result;
    if (read_result.bytes) memcpy(buffer,read_bytes,read_result.bytes);
    taskENTER_CRITICAL();
    read_state=READ_FREE;
    taskEXIT_CRITICAL();
    return true;
}

/* GraphicsTask is the only client. StorageTask owns the queued request and reply. */
bool system_xmb_submit(const XmbStorageRequest *request)
{
    if (!request || xmb_state!=READ_FREE) return false;
    xmb_request=*request;
    taskENTER_CRITICAL();
    xmb_state=READ_QUEUED;
    bool queued=enqueue(XMB_REQUEST);
    if (!queued) xmb_state=READ_FREE;
    taskEXIT_CRITICAL();
    return queued;
}

bool system_xmb_take(XmbStorageResult *result,XmbCatalog *catalog,XmbDirectory *directory,
                     XmbGame *game,XmbPhotoStrip *photo,XmbPreferences *prefs)
{
    taskENTER_CRITICAL();
    bool ready=xmb_state==READ_READY;
    taskEXIT_CRITICAL();
    if (!ready || !result) return false;
    *result=xmb_reply.status;
    switch (result->operation) {
    case XMB_STORAGE_CATALOG: *catalog=xmb_reply.catalog; break;
    case XMB_STORAGE_DIRECTORY: case XMB_STORAGE_MEDIA: *directory=xmb_reply.directory; break;
    case XMB_STORAGE_GAME: *game=xmb_reply.game; break;
    case XMB_STORAGE_PHOTO: case XMB_STORAGE_WALLPAPER: *photo=xmb_reply.photo; break;
    case XMB_STORAGE_PREF_LOAD: *prefs=xmb_reply.prefs; break;
    default: break;
    }
    taskENTER_CRITICAL();
    xmb_state=READ_FREE;
    taskEXIT_CRITICAL();
    return true;
}

static void yield_scan(void) { system_delay_ms(1); }

static void run_xmb_request(void)
{
    if (console_sd_job()==CONSOLE_SD_IDLE)
        xmb_storage_execute(&xmb_request,&xmb_reply,yield_scan);
    else {
        memset(&xmb_reply,0,sizeof xmb_reply);
        xmb_reply.status.operation=xmb_request.operation;
        xmb_reply.status.result=ST_BUSY;
    }
    taskENTER_CRITICAL();
    xmb_state=READ_READY;
    taskEXIT_CRITICAL();
}

static void read_resource(void)
{
    size_t count=0;
    StorageHandle file;
    StorageResult result=ST_BUSY;
    if (console_sd_job()==CONSOLE_SD_IDLE) {
        result=storage_open(&file,read_request.path,ST_READ);
        if (result==ST_OK) {
            result=storage_seek(file,read_request.offset,ST_SEEK_SET);
            if (result==ST_OK) result=storage_read(file,read_bytes,read_request.bytes,&count);
            StorageResult close=storage_close(file);
            if (close!=ST_OK) {
                /* A transport error invalidates all handles, including the browser. */
                console_browser_close();
                storage_detach();
                if (result==ST_OK) result=close;
            }
        }
    }
    read_result=(SystemReadResult){read_request.token,(uint32_t)count,result};
    taskENTER_CRITICAL();
    read_state=READ_READY;
    taskEXIT_CRITICAL();
}

static void publish(unsigned command)
{
    published_view.card=*storage_get_info();
    const StorageEntry *entry=console_browser_entry();
    published_view.entry_valid=entry!=NULL;
    if (entry) published_view.entry=*entry;
    strcpy(published_view.directory,console_browser_path());
    strcpy(published_view.selected,console_selected_path());
    published_view.job=console_sd_job();
    published_view.completed_command=command;
    console_diagnostics.mounted=storage_get_status();
    console_storage_publish();
    (void)xQueueOverwrite(views,&published_view);
    system_graphics_signal(SYS_WAKE_STORAGE);
}

static void dispatch(unsigned command)
{
    if (command==GAME_REQUEST) { game_storage_run(console_sd_job()==CONSOLE_SD_IDLE); return; }
    if (command==XMB_REQUEST) { run_xmb_request(); return; }
    if (command==RESOURCE_READ) { read_resource(); return; }
    if (command==SYS_STOP) { console_sd_stop(); return; }
    if (console_sd_job()!=CONSOLE_SD_IDLE) return;
    switch (command) {
    case SYS_MOUNT:
        published_view.volume=(StorageVolume){0};
        (void)console_sd_mount();
        break;
    case SYS_SCAN: (void)console_sd_scan(&published_view.volume); break;
    case SYS_DIRECTORY_OPEN: (void)console_browser_open(); break;
    case SYS_DIRECTORY_NEXT: (void)console_browser_next(); break;
    case SYS_DIRECTORY_PARENT: (void)console_browser_parent(); break;
    case SYS_DIRECTORY_SELECT: (void)console_browser_select(); break;
    case SYS_DIRECTORY_CLOSE: console_browser_close(); break;
    case SYS_READ_TEST: (void)console_sd_begin_read(false); break;
    case SYS_WRITE_TEST:
        published_view.volume.free_valid=false;
        (void)console_sd_begin_write();
        break;
    case SYS_COMBINED: (void)console_sd_begin_read(true); break;
    default: break;
    }
}

void system_storage_task(void *unused)
{
    (void)unused;
    system_fpu_probe(SYS_STORAGE,0x3f800000U);
    console_sd_init();
    unsigned batch=0;
    uint32_t last=system_ms();
    for (;;) {
        uint8_t command;
        const ConsoleSdJob job=console_sd_job();
        if (xQueueReceive(requests,&command,job==CONSOLE_SD_IDLE?portMAX_DELAY:0)==pdPASS) {
            system_task_count(SYS_STORAGE);
            dispatch(command);
            publish(command);
        } else if (job!=CONSOLE_SD_IDLE) {
            system_task_count(SYS_STORAGE);
            bool done=console_sd_step();
            if (done || job!=console_sd_job()) publish(UINT32_MAX);
            if (system_ms()-last>=50U) {
                console_storage_publish();
                last=system_ms();
            }
            /* Even back-to-back cached operations leave service time for
               System and Idle. IDMA completions normally provide this gap. */
            if (++batch==16) { batch=0; vTaskDelay(1); }
        }
    }
}
