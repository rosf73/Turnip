// Round 240x240 LCD: framebuffer and basic drawing.
// Drawing functions only touch the framebuffer; display_flush() shows it.
#pragma once

#include <stdint.h>

#include "esp_err.h"

#define LCD_W 240
#define LCD_H 240

// Returns ESP_ERR_NO_MEM if the framebuffer does not fit in PSRAM.
esp_err_t display_init(void);

uint16_t display_rgb(uint8_t r, uint8_t g, uint8_t b);
void display_fill(uint16_t color);
void display_fill_ellipse(int cx, int cy, int rx, int ry, uint16_t color);

// Thick arc with round ends. Angles in degrees, clockwise on screen:
// 0 = right, 90 = bottom, 180 = left, 270 = top.
void display_draw_arc(int cx, int cy, int rx, int ry, int deg0, int deg1,
                      int thick, uint16_t color);

// Straight line with round ends.
void display_draw_line(int x0, int y0, int x1, int y1, int thick, uint16_t color);

// Lower half of an ellipse: flat top edge at y = top, round bottom.
void display_fill_bowl(int cx, int top, int rx, int ry, uint16_t color);

// Number from 0 to 99 in blocky digits, centred on (cx, cy). A digit is
// 5 x 7 dots and a dot is scale x scale pixels.
void display_draw_number(int cx, int cy, int number, int scale, uint16_t color);

// Returns once the picture is on the screen.
void display_flush(void);
