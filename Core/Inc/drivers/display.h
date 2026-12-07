#ifndef DISPLAY_H
#define DISPLAY_H
#include <stdbool.h>
#include <stdint.h>

#define TFT_WIDTH 320
#define TFT_HEIGHT 240
extern uint16_t display_canvas[TFT_HEIGHT][TFT_WIDTH];
extern uint32_t display_error, display_spi_hz;

void display_init(uint32_t now);
void display_update(uint32_t now);
bool display_ready(void);
bool display_frame_sent(void);
void display_present(void);
#endif
