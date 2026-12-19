#include "face.h"

#include <stdbool.h>
#include <stdint.h>

#include "display.h"
#include "esp_timer.h"

#define BLINK_PERIOD_MS 3400
#define BLINK_LENGTH_MS 150

#define EYE_LEFT_X 67
#define EYE_RIGHT_X 173
#define EYE_Y 84
#define EYE_R 24
#define MOUTH_X 120
#define MOUTH_Y 146  // top edge of the mouth

static int64_t s_start_us;
static int s_last_mouth = -1;
static bool s_last_blink = false;

static void draw_face(int mouth_step, bool blink) {
    uint16_t bg = display_rgb(0, 0, 0);
    uint16_t line = display_rgb(45, 176, 238);  // sky blue

    display_fill(bg);

    if (blink) {
        // Smiling arches; +16 centres them on the round eyes.
        display_draw_arc(EYE_LEFT_X, EYE_Y + 16, 26, 26, 195, 345, 14, line);
        display_draw_arc(EYE_RIGHT_X, EYE_Y + 16, 26, 26, 195, 345, 14, line);
    } else {
        display_fill_ellipse(EYE_LEFT_X, EYE_Y, EYE_R, EYE_R, line);
        display_fill_ellipse(EYE_RIGHT_X, EYE_Y, EYE_R, EYE_R, line);
    }

    if (mouth_step <= 0) {
        display_draw_arc(MOUTH_X, MOUTH_Y, 42, 26, 15, 165, 12, line);
    } else {
        int ry = 26 + mouth_step * 3;  // 29..56 px tall
        display_fill_bowl(MOUTH_X, MOUTH_Y, 50, ry, line);
        display_fill_bowl(MOUTH_X, MOUTH_Y + 12, 34, ry - 24, bg);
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
