// Turnip wiring (power OFF while wiring):
//   Display VCC -> 3V3 (not 5V), GND -> GND
//   SCL -> GPIO12 (SPI clock, despite the I2C-style label)
//   SDA -> GPIO11 (SPI MOSI, despite the I2C-style label)
//   DC  -> GPIO9, CS -> GPIO10, RST -> GPIO14
//   Mic: SCK GPIO4, WS GPIO5, SD GPIO6, L/R -> GND
//   Onboard RGB LED: GPIO48
//   IR receiver: red (+) -> 3V3 (not 5V), black (-) -> GND, white (IN) -> GPIO15
#pragma once

#include "driver/gpio.h"

#define PIN_LCD_SCL GPIO_NUM_12
#define PIN_LCD_SDA GPIO_NUM_11
#define PIN_LCD_DC GPIO_NUM_9
#define PIN_LCD_CS GPIO_NUM_10
#define PIN_LCD_RST GPIO_NUM_14

#define PIN_MIC_SCK GPIO_NUM_4
#define PIN_MIC_WS GPIO_NUM_5
#define PIN_MIC_SD GPIO_NUM_6

#define PIN_LED GPIO_NUM_48

#define PIN_IR GPIO_NUM_15
