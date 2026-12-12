#ifndef CONSOLE_FREERTOS_CONFIG_H
#define CONSOLE_FREERTOS_CONFIG_H

#include <stdint.h>
#include <stddef.h>

void system_assertion(const char *file, unsigned line);

#define configCPU_CLOCK_HZ                         480000000UL
#define configTICK_RATE_HZ                          1000U
#define configUSE_PREEMPTION                       1
#define configUSE_TIME_SLICING                     1
#define configUSE_TICKLESS_IDLE                     0
#define configMAX_PRIORITIES                        5
#define configMINIMAL_STACK_SIZE                    256
#define configMAX_TASK_NAME_LEN                     12
#define configUSE_16_BIT_TICKS                      0
#define configSUPPORT_STATIC_ALLOCATION             1
#define configSUPPORT_DYNAMIC_ALLOCATION            0
#define configKERNEL_PROVIDED_STATIC_MEMORY         0
#define configUSE_IDLE_HOOK                         1
#define configUSE_TICK_HOOK                         0
#define configCHECK_FOR_STACK_OVERFLOW              2
#define configUSE_TASK_NOTIFICATIONS                1
#define configTASK_NOTIFICATION_ARRAY_ENTRIES       1
#define configUSE_MUTEXES                           0
#define configUSE_TIMERS                            0
#define configQUEUE_REGISTRY_SIZE                   0
#define configUSE_PORT_OPTIMISED_TASK_SELECTION     1
#define configCHECK_HANDLER_INSTALLATION            1
#define configUSE_TRACE_FACILITY                    0
#define configGENERATE_RUN_TIME_STATS               0
#define configPRIO_BITS                             4
#define configKERNEL_INTERRUPT_PRIORITY             (15U << (8U - configPRIO_BITS))
#define configMAX_SYSCALL_INTERRUPT_PRIORITY        (5U << (8U - configPRIO_BITS))
#define configASSERT(condition) do { if (!(condition)) system_assertion(__FILE__, __LINE__); } while (0)
#define INCLUDE_xTaskGetCurrentTaskHandle           1
#define INCLUDE_vTaskSuspend                        1
#define INCLUDE_vTaskDelay                          1
#define INCLUDE_xTaskDelayUntil                     1
#define INCLUDE_xTaskGetSchedulerState              1
#define INCLUDE_uxTaskGetStackHighWaterMark         1

#endif
