#include "lottery.h"

#include <math.h>
#include <stddef.h>

#include "display.h"
#include "esp_log.h"
#include "esp_random.h"

#define HIGHEST 45

// One ball: rolls down the ramp, falls off and bounces, shows its number,
// rises to its place.
#define ROLL_MS 750
#define DROP_MS 300
#define BOUNCE_MS 260
#define SHOW_MS 850
#define GROW_MS 180    // at the start of SHOW_MS
#define RISE_MS 450
#define BALL_MS (ROLL_MS + DROP_MS + BOUNCE_MS + SHOW_MS + RISE_MS)
#define RESULT_MS 10000  // after the last ball

#define ROLL_R 20
#define SHOW_R 44
#define PLACE_R 16

#define RAMP_X 104      // right end; the left end is the edge of the screen
#define RAMP_LEFT_Y 152
#define RAMP_Y 174
#define RAMP_THICK 6
#define DROP_X 120      // where the ball lands
#define DROP_Y 196
#define BOUNCE_PX 16
#define SHOW_X 120
#define SHOW_Y 156

#define CENTER 120
#define RING_R 97          // the places are on a circle inside the edge
#define RING_FIRST 198.5f  // degrees, clockwise on screen, 270 = top
#define RING_STEP 21.5f
#define RING_BONUS_GAP 14.0f

typedef struct {
    float x, y, r;
} ball_t;

static const char *TAG = "lottery";
static bool s_running;
static bool s_result_drawn;
static int64_t s_start_ms;  // -1 until the first update
static uint8_t s_numbers[LOTTERY_BALLS];

static bool valid(const uint8_t *numbers) {
    bool seen[HIGHEST + 1] = {false};
    for (int i = 0; i < LOTTERY_BALLS; i++) {
        int n = numbers[i];
        if (n < 1 || n > HIGHEST || seen[n]) return false;
        seen[n] = true;
    }
    return true;
}

static void draw_numbers(void) {
    uint8_t drum[HIGHEST];
    for (int i = 0; i < HIGHEST; i++) drum[i] = i + 1;
    for (int i = 0; i < LOTTERY_BALLS; i++) {
        int pick = i + esp_random() % (HIGHEST - i);
        s_numbers[i] = drum[pick];
        drum[pick] = drum[i];
    }
}

void lottery_start(const uint8_t *numbers) {
    if (numbers != NULL && valid(numbers)) {
        for (int i = 0; i < LOTTERY_BALLS; i++) s_numbers[i] = numbers[i];
    } else {
        draw_numbers();
    }
    s_running = true;
    s_result_drawn = false;
    s_start_ms = -1;
    ESP_LOGI(TAG, "%d %d %d %d %d %d + %d", s_numbers[0], s_numbers[1], s_numbers[2],
             s_numbers[3], s_numbers[4], s_numbers[5], s_numbers[6]);
}

void lottery_stop(void) {
    s_running = false;
}

bool lottery_running(void) {
    return s_running;
}

// The colours of the Korean lottery.
static uint16_t ball_color(int number) {
    if (number <= 10) return display_rgb(251, 196, 0);
    if (number <= 20) return display_rgb(90, 180, 255);
    if (number <= 30) return display_rgb(255, 110, 110);
    if (number <= 40) return display_rgb(170, 170, 180);
    return display_rgb(150, 215, 50);
}

static float ramp_y(float x) {
    return RAMP_LEFT_Y + (RAMP_Y - RAMP_LEFT_Y) * x / RAMP_X;
}

static float mix(float from, float to, float part) {
    return from + (to - from) * part;
}

static float ring_angle(int place) {
    float gap = place == LOTTERY_BALLS - 1 ? RING_BONUS_GAP : 0;
    return RING_FIRST + RING_STEP * place + gap;
}

static ball_t on_ring(float degrees, float r) {
    float a = degrees * 3.14159265f / 180.0f;
    return (ball_t){CENTER + RING_R * cosf(a), CENTER + RING_R * sinf(a), r};
}

static void draw_ball(ball_t ball, int number) {
    int x = lroundf(ball.x), y = lroundf(ball.y), r = lroundf(ball.r);
    display_fill_ellipse(x, y, r, r, ball_color(number));
    if (r >= 28) {  // too small for a label otherwise
        display_fill_ellipse(x, y, r * 4 / 5, r * 4 / 5, display_rgb(255, 255, 255));
    }
    display_draw_number(x, y, number, r / 8, display_rgb(20, 20, 30));
}

// Its number is hidden while it rolls; a white spot shows that it turns.
static void draw_rolling(float x, float y, int number) {
    display_fill_ellipse(lroundf(x), lroundf(y), ROLL_R, ROLL_R, ball_color(number));
    float turn = x / ROLL_R;
    display_fill_ellipse(lroundf(x + 10 * cosf(turn)), lroundf(y + 10 * sinf(turn)), 6, 6,
                         display_rgb(255, 255, 255));
}

static void draw_moving_ball(int place, int t) {
    int number = s_numbers[place];
    float end_y = RAMP_Y - RAMP_THICK / 2 - ROLL_R;
    if (t < ROLL_MS) {
        float part = (float)t / ROLL_MS;
        float x = mix(-ROLL_R, RAMP_X, part * (0.4f + 0.6f * part));  // speeds up
        draw_rolling(x, ramp_y(x) - RAMP_THICK / 2 - ROLL_R, number);
        return;
    }
    t -= ROLL_MS;
    if (t < DROP_MS + BOUNCE_MS) {
        float x = mix(RAMP_X, DROP_X, (float)t / (DROP_MS + BOUNCE_MS));
        float y;
        if (t < DROP_MS) {
            float part = (float)t / DROP_MS;
            y = mix(end_y, DROP_Y, part * part);
        } else {
            float part = (float)(t - DROP_MS) / BOUNCE_MS;
            y = DROP_Y - BOUNCE_PX * 4 * part * (1 - part);
        }
        draw_rolling(x, y, number);
        return;
    }
    t -= DROP_MS + BOUNCE_MS;
    if (t < SHOW_MS) {
        float part = t < GROW_MS ? (float)t / GROW_MS : 1;
        draw_ball((ball_t){mix(DROP_X, SHOW_X, part), mix(DROP_Y, SHOW_Y, part),
                           mix(ROLL_R, SHOW_R, part)}, number);
        return;
    }
    float part = (float)(t - SHOW_MS) / RISE_MS;
    part = part * part * (3 - 2 * part);  // starts and stops gently
    ball_t goal = on_ring(ring_angle(place), PLACE_R);
    draw_ball((ball_t){mix(SHOW_X, goal.x, part), mix(SHOW_Y, goal.y, part),
                       mix(SHOW_R, goal.r, part)}, number);
}

static void draw_places(int done) {
    for (int i = 0; i < LOTTERY_BALLS; i++) {
        ball_t place = on_ring(ring_angle(i), PLACE_R);
        if (i < done) {
            draw_ball(place, s_numbers[i]);
        } else {
            display_fill_ellipse(lroundf(place.x), lroundf(place.y), 3, 3,
                                 display_rgb(60, 60, 70));
        }
    }
    ball_t plus = on_ring((ring_angle(LOTTERY_BALLS - 2) + ring_angle(LOTTERY_BALLS - 1)) / 2, 0);
    int x = lroundf(plus.x), y = lroundf(plus.y);
    uint16_t white = display_rgb(255, 255, 255);
    display_draw_line(x - 5, y, x + 5, y, 4, white);
    display_draw_line(x, y - 5, x, y + 5, 4, white);
}

// A small pleased Turnip under the result.
static void draw_small_face(void) {
    uint16_t sky_blue = display_rgb(45, 176, 238);
    display_draw_arc(90, 150, 14, 14, 195, 345, 8, sky_blue);
    display_draw_arc(150, 150, 14, 14, 195, 345, 8, sky_blue);
    display_draw_arc(120, 162, 24, 16, 15, 165, 8, sky_blue);
}

void lottery_update(int64_t now_ms) {
    if (!s_running) return;
    if (s_start_ms < 0) s_start_ms = now_ms;
    int t = (int)(now_ms - s_start_ms);
    int done = t / BALL_MS;
    if (done >= LOTTERY_BALLS) {
        if (t >= LOTTERY_BALLS * BALL_MS + RESULT_MS) {
            s_running = false;
            return;
        }
        if (s_result_drawn) return;
        s_result_drawn = true;
        done = LOTTERY_BALLS;
    }

    display_fill(display_rgb(0, 0, 0));
    draw_places(done);
    if (done < LOTTERY_BALLS) {
        display_draw_line(0, RAMP_LEFT_Y, RAMP_X, RAMP_Y, RAMP_THICK, display_rgb(90, 90, 110));
        draw_moving_ball(done, t % BALL_MS);
    } else {
        draw_small_face();
    }
    display_flush();
}

void lottery_draw_icon(int cx, int cy) {
    display_fill_ellipse(cx - 14, cy - 13, 13, 13, ball_color(25));
    display_fill_ellipse(cx + 14, cy - 13, 13, 13, ball_color(15));
    draw_ball((ball_t){cx, cy + 8, 20}, 7);
}
