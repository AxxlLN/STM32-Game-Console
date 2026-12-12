#ifndef CONSOLE_FIRMWARE_PLATFORM_H
#define CONSOLE_FIRMWARE_PLATFORM_H

#include "diagnostics.h"
#include "graphics.h"
#include "input.h"
#include "rgb.h"

enum { CONSOLE_CPU_HZ=480000000 };
void console_platform_start(void);
void console_platform_publish(void);
void console_storage_publish(void);
void console_input_sample(uint32_t now_ms, uint32_t missed_periods);
uint32_t console_poll_count(void);
uint32_t console_poll_max(void);
void console_spi_service(bool dma_completed);
uint32_t console_ms(void);
bool console_event(InputEvent *event);
InputSnapshot console_input(void);
void console_led(unsigned rgb);
uint32_t console_cycles(void);
void console_fault(unsigned code);
GfxFrame *console_begin_frame(void);
bool console_display_busy(void);
bool console_render_busy(void);
void console_dma_banner(GfxFrame *frame, GfxRect rect, uint16_t rgb565);
void console_present(GfxFrame *frame);
void console_display_poll(void);
void console_combined_begin(void);
void console_combined_end(void);
void console_combined_render(void);
void console_observe_overlap(bool *spi, bool *dma2d);
#endif
