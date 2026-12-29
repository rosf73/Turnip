// Assumes the common 1.28" 240x240 round SPI module driven by GC9A01
// (7 pins: VCC GND SCL SDA DC CS RST, backlight hardwired on).
// If the module label says a different controller, stop and swap the
// driver first - wiring stays the same for most SPI panels.

#include "display.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "board_pins.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_gc9a01.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

// If colours look scrambled on your module, flip this to 0.
#define TURNIP_SWAP_BYTES 1
// If colours look like a photo negative, flip this to 0.
#define TURNIP_INVERT_COLOR 1

// The picture is sent in strips of this many rows, through a small buffer in
// internal memory. In one go the driver would copy all 115 KB of it there, which
// leaves too little for Tailscale (tailnet.c).
#define STRIP_ROWS 20
#define STRIP_BYTES (LCD_W * STRIP_ROWS * sizeof(uint16_t))

static esp_lcd_panel_handle_t s_panel;
static uint16_t *s_fb;  // 240x240 RGB565 in PSRAM
static uint16_t *s_strip;
static SemaphoreHandle_t s_sent;

static bool on_sent(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event,
                    void *user_data) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_sent, &woken);
    return woken == pdTRUE;
}

static void panel_init(void) {
    spi_bus_config_t bus_cfg = {
        .sclk_io_num = PIN_LCD_SCL,
        .mosi_io_num = PIN_LCD_SDA,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = STRIP_BYTES,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_LCD_DC,
        .cs_gpio_num = PIN_LCD_CS,
        .pclk_hz = 40 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
        .on_color_trans_done = on_sent,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST,
                                             &io_cfg, &io));

    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        // This module swaps red and blue: with RGB, sky blue shows up yellow.
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_gc9a01(io, &panel_cfg, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(s_panel, TURNIP_INVERT_COLOR));
    // This panel is normally mirrored in x. It is mounted upside down, which
    // needs the opposite in both axes.
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(s_panel, false, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));
}

esp_err_t display_init(void) {
    s_fb = heap_caps_malloc(LCD_W * LCD_H * sizeof(uint16_t),
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_strip = heap_caps_malloc(STRIP_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_sent = xSemaphoreCreateBinary();
    if (s_fb == NULL || s_strip == NULL || s_sent == NULL) return ESP_ERR_NO_MEM;

    panel_init();
    return ESP_OK;
}

uint16_t display_rgb(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t c = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
#if TURNIP_SWAP_BYTES
    c = (uint16_t)((c >> 8) | (c << 8));
#endif
    return c;
}

void display_fill(uint16_t color) {
    for (int i = 0; i < LCD_W * LCD_H; i++) s_fb[i] = color;
}

void display_fill_ellipse(int cx, int cy, int rx, int ry, uint16_t color) {
    if (rx < 1) rx = 1;
    if (ry < 1) ry = 1;
    for (int y = cy - ry; y <= cy + ry; y++) {
        if (y < 0 || y >= LCD_H) continue;
        float dy = (float)(y - cy) / (float)ry;
        int span = (int)(rx * sqrtf(1.0f - dy * dy));
        int x0 = cx - span < 0 ? 0 : cx - span;
        int x1 = cx + span >= LCD_W ? LCD_W - 1 : cx + span;
        for (int x = x0; x <= x1; x++) s_fb[y * LCD_W + x] = color;
    }
}

void display_draw_arc(int cx, int cy, int rx, int ry, int deg0, int deg1,
                      int thick, uint16_t color) {
    for (int deg = deg0; deg <= deg1; deg += 3) {
        float a = (float)deg * 3.14159265f / 180.0f;
        int x = (int)lroundf(cx + rx * cosf(a));
        int y = (int)lroundf(cy + ry * sinf(a));
        display_fill_ellipse(x, y, thick / 2, thick / 2, color);
    }
}

void display_draw_line(int x0, int y0, int x1, int y1, int thick, uint16_t color) {
    int dx = x1 - x0, dy = y1 - y0;
    int steps = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    for (int i = 0; i <= steps; i++) {
        int x = steps ? x0 + dx * i / steps : x0;
        int y = steps ? y0 + dy * i / steps : y0;
        display_fill_ellipse(x, y, thick / 2, thick / 2, color);
    }
}

void display_fill_bowl(int cx, int top, int rx, int ry, uint16_t color) {
    for (int y = top; y <= top + ry; y++) {
        if (y < 0 || y >= LCD_H) continue;
        float dy = (float)(y - top) / (float)ry;
        int span = (int)(rx * sqrtf(1.0f - dy * dy));
        for (int x = cx - span; x <= cx + span; x++) {
            if (x >= 0 && x < LCD_W) s_fb[y * LCD_W + x] = color;
        }
    }
}

void display_draw_number(int cx, int cy, int number, int scale, uint16_t color) {
    static const uint8_t digits[10][7] = {  // one row per byte, leftmost dot = 0x10
        {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
        {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
        {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
        {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
        {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    };
    int count = number >= 10 ? 2 : 1;
    int left = cx - (count * 6 - 1) * scale / 2;
    int top = cy - 7 * scale / 2;
    for (int i = 0; i < count; i++) {
        const uint8_t *rows = digits[(i == count - 1 ? number : number / 10) % 10];
        for (int y = 0; y < 7 * scale; y++) {
            for (int x = 0; x < 5 * scale; x++) {
                if (!(rows[y / scale] & (0x10 >> (x / scale)))) continue;
                int px = left + i * 6 * scale + x, py = top + y;
                if (px >= 0 && px < LCD_W && py >= 0 && py < LCD_H) {
                    s_fb[py * LCD_W + px] = color;
                }
            }
        }
    }
}

void display_flush(void) {
    for (int y = 0; y < LCD_H; y += STRIP_ROWS) {
        memcpy(s_strip, s_fb + y * LCD_W, STRIP_BYTES);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(s_panel, 0, y, LCD_W, y + STRIP_ROWS, s_strip));
        // It is sent in the background; the next strip must not overwrite it.
        xSemaphoreTake(s_sent, portMAX_DELAY);
    }
}
