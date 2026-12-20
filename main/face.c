#include "face.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "display.h"
#include "esp_timer.h"

#define BLINK_PERIOD_MS 3400
#define BLINK_LENGTH_MS 150

#define EYE_LEFT_X 67
#define EYE_RIGHT_X 173
#define EYE_Y 84
#define EYE_R 24
#define EYE_WIDE_R 30
#define MOUTH_X 120
#define MOUTH_Y 146  // top edge of the mouth
#define SIGN_X 112
#define SIGN_Y 54    // bottom of the no-link sign

static int64_t s_start_us;
static face_pose_t s_last_pose;
static bool s_last_blink;
static bool s_refresh;

static void draw_eye(int x, int y, face_eyes_t eyes, bool blink, uint16_t line) {
    switch (eyes) {
        case FACE_EYES_ROUND:
            if (blink) {
                // Smiling arch; +16 centres it on the round eye.
                display_draw_arc(x, y + 16, 26, 26, 195, 345, 14, line);
            } else {
                display_fill_ellipse(x, y, EYE_R, EYE_R, line);
            }
            break;
        case FACE_EYES_WIDE:
            display_fill_ellipse(x, y, EYE_WIDE_R, EYE_WIDE_R, line);
            break;
        case FACE_EYES_HALF:
            display_fill_bowl(x, y, EYE_R, EYE_R, line);
            break;
        case FACE_EYES_CLOSED:
            display_draw_arc(x, y, 24, 14, 15, 165, 10, line);
            break;
    }
}

static void draw_mouth(const face_pose_t *pose, uint16_t line, uint16_t bg) {
    switch (pose->mouth) {
        case FACE_MOUTH_SMILE:
            if (pose->mouth_step <= 0) {
                display_draw_arc(MOUTH_X, MOUTH_Y, 42, 26, 15, 165, 12, line);
            } else {
                int ry = 26 + pose->mouth_step * 3;  // 29..56 px tall
                display_fill_bowl(MOUTH_X, MOUTH_Y, 50, ry, line);
                display_fill_bowl(MOUTH_X, MOUTH_Y + 12, 34, ry - 24, bg);
            }
            break;
        case FACE_MOUTH_FLAT:
            display_draw_line(MOUTH_X - 26, MOUTH_Y + 18, MOUTH_X + 26, MOUTH_Y + 18,
                              12, line);
            break;
        case FACE_MOUTH_SMALL:
            display_fill_ellipse(MOUTH_X, MOUTH_Y + 18, 15, 17, line);
            display_fill_ellipse(MOUTH_X, MOUTH_Y + 18, 6, 8, bg);
            break;
    }
}

static void draw_z(int x, int y, int size, uint16_t color) {
    display_draw_line(x, y, x + size, y, 4, color);
    display_draw_line(x + size, y, x, y + size, 4, color);
    display_draw_line(x, y + size, x + size, y + size, 4, color);
}

static void draw_sign(const face_pose_t *pose, uint16_t line) {
    uint16_t orange = display_rgb(255, 140, 60);
    switch (pose->sign) {
        case FACE_SIGN_NONE:
            break;
        case FACE_SIGN_NO_LINK:
            display_fill_ellipse(SIGN_X, SIGN_Y, 4, 4, orange);
            display_draw_arc(SIGN_X, SIGN_Y, 16, 16, 225, 315, 6, orange);
            display_draw_arc(SIGN_X, SIGN_Y, 30, 30, 225, 315, 6, orange);
            // A small "x" beside it; a slash across would blur at this size.
            display_draw_line(SIGN_X + 22, SIGN_Y - 9, SIGN_X + 33, SIGN_Y + 2,
                              5, orange);
            display_draw_line(SIGN_X + 33, SIGN_Y - 9, SIGN_X + 22, SIGN_Y + 2,
                              5, orange);
            break;
        case FACE_SIGN_SLEEP:
            if (pose->sign_step >= 1) draw_z(128, 54, 10, line);
            if (pose->sign_step >= 2) draw_z(144, 36, 13, line);
            if (pose->sign_step >= 3) draw_z(160, 16, 16, line);
            break;
    }
}

static void draw_face(const face_pose_t *pose, bool blink) {
    uint16_t bg = display_rgb(0, 0, 0);
    uint16_t line = display_rgb(45, 176, 238);  // sky blue

    display_fill(bg);
    int eye_y = EYE_Y + pose->look_y;
    draw_eye(EYE_LEFT_X + pose->look_x, eye_y, pose->eyes, blink, line);
    draw_eye(EYE_RIGHT_X + pose->look_x, eye_y, pose->eyes, blink, line);
    draw_mouth(pose, line, bg);
    draw_sign(pose, line);
    display_flush();
}

void face_init(void) {
    s_last_pose = (face_pose_t){0};
    s_last_blink = false;
    draw_face(&s_last_pose, false);
    s_start_us = esp_timer_get_time();
}

void face_refresh(void) {
    s_refresh = true;
}

void face_update(const face_pose_t *pose) {
    int64_t t_ms = (esp_timer_get_time() - s_start_us) / 1000;
    bool blink = pose->eyes == FACE_EYES_ROUND &&
                 (t_ms % BLINK_PERIOD_MS) < BLINK_LENGTH_MS;
    // Every member is int-sized, so there is no padding to upset memcmp.
    if (!s_refresh && memcmp(pose, &s_last_pose, sizeof(*pose)) == 0 &&
        blink == s_last_blink) {
        return;
    }
    s_refresh = false;

    draw_face(pose, blink);
    s_last_pose = *pose;
    s_last_blink = blink;
}
