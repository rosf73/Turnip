// Turnip's face: sky-blue eyes and a mouth on black. Round eyes blink on
// their own, turning into smiling arches for a moment.
// Needs display_init() first.
#pragma once

#define FACE_MOUTH_MAX 10

typedef enum {
    FACE_EYES_ROUND,  // the only eyes that blink
    FACE_EYES_WIDE,
    FACE_EYES_HALF,
    FACE_EYES_CLOSED,
} face_eyes_t;

typedef enum {
    FACE_MOUTH_SMILE,  // opens with mouth_step
    FACE_MOUTH_FLAT,
    FACE_MOUTH_SMALL,  // a small round "o"
} face_mouth_t;

typedef enum {
    FACE_SIGN_NONE,
    FACE_SIGN_NO_LINK,  // Wi-Fi mark with an x
    FACE_SIGN_SLEEP,    // "z z z", as many as sign_step
} face_sign_t;

// All zeros is the resting face.
typedef struct {
    face_eyes_t eyes;
    int look_x, look_y;  // moves the eyes, in pixels; keep within +-16
    face_mouth_t mouth;
    int mouth_step;      // 0 = closed, FACE_MOUTH_MAX = wide open; for
                         // Turnip's own speech, not for sound it hears
    face_sign_t sign;
    int sign_step;       // 0..3
} face_pose_t;

// Draws the resting face and starts the blink timer.
void face_init(void);

// Makes the next face_update() redraw, after something else was on the screen.
void face_refresh(void);

// Call regularly; redraws only when the pose or the blink changed.
void face_update(const face_pose_t *pose);
