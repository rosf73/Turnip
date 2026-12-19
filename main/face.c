#include "face.h"

#include <stdbool.h>
#include <stdint.h>

#include "display.h"
#include "esp_timer.h"

#define BLINK_PERIOD_MS 3400
#define BLINK_LENGTH_MS 150

static int64_t s_start_us;
static int s_last_mouth = -1;
static bool s_last_blink = false;

static void draw_face(int mouth_step, bool blink) {
    uint16_t bg = display_rgb(0, 0, 0);
    uint16_t line = display_rgb(45, 176, 238);  // sky blue

    display_fill(bg);

    if (blink) {
        display_fill_ellipse(67, 104, 32, 4, line);
        display_fill_ellipse(173, 104, 32, 4, line);
    } else {
        display_draw_arc(67, 112, 26, 26, 195, 345, 14, line);
        display_draw_arc(173, 112, 26, 26, 195, 345, 14, line);
    }

    if (mouth_step <= 0) {
        display_draw_arc(120, 138, 42, 26, 15, 165, 12, line);
    } else {
        int ry = 26 + mouth_step * 3;  // 29..56 px tall
        display_fill_bowl(120, 138, 50, ry, line);
        display_fill_bowl(120, 150, 34, ry - 24, bg);
    }

    display_flush();
}

void face_init(void) {
    draw_face(0, false);
    s_start_us = esp_timer_get_time();
}

void face_update(int mouth_step) {
    int64_t t_ms = (esp_timer_get_time() - s_start_us) / 1000;
    bool blink = (t_ms % BLINK_PERIOD_MS) < BLINK_LENGTH_MS;
    if (mouth_step == s_last_mouth && blink == s_last_blink) return;

    draw_face(mouth_step, blink);
    s_last_mouth = mouth_step;
    s_last_blink = blink;
}
