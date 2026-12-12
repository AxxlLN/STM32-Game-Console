#ifndef CONSOLE_SYSTEM_CORE_H
#define CONSOLE_SYSTEM_CORE_H

#include "input.h"
#include "storage.h"

enum { SYS_INPUT, SYS_GRAPHICS, SYS_STORAGE, SYS_SYSTEM, SYS_IDLE, SYS_TASK_COUNT };
enum { SYS_WAKE_INPUT=1, SYS_WAKE_SPI=2, SYS_WAKE_DMA2D=4, SYS_WAKE_STORAGE=8 };
enum { SYS_INPUT_PRIORITY=4, SYS_GRAPHICS_PRIORITY=3, SYS_STORAGE_PRIORITY=2, SYS_SYSTEM_PRIORITY=1 };
enum { SYS_STORAGE_BYTES=4096 };

typedef enum {
    SYS_MOUNT, SYS_SCAN, SYS_DIRECTORY_OPEN, SYS_DIRECTORY_NEXT, SYS_DIRECTORY_PARENT,
    SYS_DIRECTORY_SELECT, SYS_DIRECTORY_CLOSE, SYS_READ_TEST, SYS_WRITE_TEST, SYS_COMBINED, SYS_STOP
} SystemStorageCommand;

typedef struct {
    StorageCard card;
    StorageVolume volume;
    StorageEntry entry;
    char directory[STORAGE_PATH], selected[STORAGE_PATH];
    unsigned job, completed_command;
    bool entry_valid;
} SystemStorageView;

/* Single application client. The service copies the path before submit returns. */
typedef struct { uint32_t token, offset, bytes; char path[STORAGE_PATH]; } SystemReadRequest;
typedef struct { uint32_t token, bytes; StorageResult result; } SystemReadResult;

void system_early_init(void);
void system_fault_capture(unsigned fault);
_Noreturn void system_start(void);
bool system_is_running(void);
uint32_t system_ms(void);
void system_led(unsigned color);
void system_led_restore(void);
bool system_input_receive(InputEvent *event);
bool system_storage_command(SystemStorageCommand command);
bool system_storage_view(SystemStorageView *view);
bool system_read_submit(const SystemReadRequest *request);
bool system_read_take(SystemReadResult *result, void *buffer, uint32_t capacity);
uint32_t system_graphics_wait(uint32_t ticks);
void system_storage_wait(void);
void system_delay_ms(uint32_t duration);
void system_spi_irq(void);
void system_dma2d_irq(void);
void system_sd_irq(void);
void system_graphics_task(void *unused);
void system_task_count(unsigned task);
void system_storage_task(void *unused);
void system_storage_init(void);
void system_fpu_probe(unsigned task, uint32_t bits);
void system_graphics_signal(unsigned flags);
#endif
