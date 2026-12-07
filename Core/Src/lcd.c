#include "lcd.h"
#include <stddef.h>

extern SPI_HandleTypeDef hspi1;

static void LCD_WriteCmd(uint8_t cmd) {
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_1, GPIO_PIN_RESET); // DC = 0
    HAL_SPI_Transmit(&hspi1, &cmd, 1, HAL_MAX_DELAY);
}

static void LCD_WriteData(uint8_t *buff, size_t buff_size) {
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_1, GPIO_PIN_SET); // DC = 1
    HAL_SPI_Transmit(&hspi1, buff, buff_size, HAL_MAX_DELAY);
}

void LCD_Init(void) {
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_RESET);
    HAL_Delay(50);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_SET);
    HAL_Delay(150);

    LCD_WriteCmd(0x01); // Software Reset
    HAL_Delay(150);

    LCD_WriteCmd(0x11); // Sleep Out
    HAL_Delay(50);

    LCD_WriteCmd(0x3A); // Pixel Format
    uint8_t color_mode = 0x55; // 16-bit RGB565
    LCD_WriteData(&color_mode, 1);

    LCD_WriteCmd(0x36); // Memory Access Control
    uint8_t madctl = 0x00;
    LCD_WriteData(&madctl, 1);

    LCD_WriteCmd(0x21); // Inversion On
    LCD_WriteCmd(0x29); // Display On
    HAL_Delay(50);
}

void LCD_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    LCD_WriteCmd(0x2A);
    uint8_t cas[4] = { (x0 >> 8) & 0xFF, x0 & 0xFF, (x1 >> 8) & 0xFF, x1 & 0xFF };
    LCD_WriteData(cas, 4);

    LCD_WriteCmd(0x2B);
    uint8_t ras[4] = { (y0 >> 8) & 0xFF, y0 & 0xFF, (y1 >> 8) & 0xFF, y1 & 0xFF };
    LCD_WriteData(ras, 4);

    LCD_WriteCmd(0x2C);
}

void LCD_FillColor(uint16_t color) {
    LCD_SetWindow(0, 0, ST7789_TFTWIDTH - 1, ST7789_TFTHEIGHT - 1);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_1, GPIO_PIN_SET);

    uint8_t high = color >> 8;
    uint8_t low = color & 0xFF;

    for (int i = 0; i < ST7789_TFTWIDTH * ST7789_TFTHEIGHT; i++) {
        HAL_SPI_Transmit(&hspi1, &high, 1, HAL_MAX_DELAY);
        HAL_SPI_Transmit(&hspi1, &low, 1, HAL_MAX_DELAY);
    }
}
