#ifndef LCD_H
#define LCD_H

#include "main.h"

#define ST7789_TFTWIDTH  240
#define ST7789_TFTHEIGHT 240

void LCD_Init(void);
void LCD_FillColor(uint16_t color);

#endif
