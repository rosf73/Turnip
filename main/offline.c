#include "offline.h"

#include <stdlib.h>

#define NO_LINK_MS 2500
#define STARTLED_MS 700
#define SLEEPY_AFTER_MS 60000
#define ASLEEP_AFTER_MS 90000
#define SNORE_STEP_MS 700
#define SLEEPY_BLINK_MS 300   // slower than a blink while awake
#define SLEEPY_BLINK_GAP_MIN_MS 1200
#define SLEEPY_BLINK_GAP_MAX_MS 5000

#define LOOK_STEP_PX 4        // eye movement per update

static offline_state_t s_state;
static int64_t s_state_ms;        // when the state began
static int64_t s_active_ms;       // last poke, or the start
static bool s_connected;

static int s_look_x, s_look_y;    // where the eyes are
static int s_goal_x, s_goal_y;    // where they are going
static int64_t s_next_look_ms;
static int64_t s_next_blink_ms;   // while sleepy; face.c blinks the round eyes

static void enter(offline_state_t state, int64_t now_ms) {
    s_state = state;
    s_state_ms = now_ms;
}

static int random_between(int low, int high) {
    return low + rand() % (high - low + 1);
}

static int step_toward(int from, int to) {
    if (to > from + LOOK_STEP_PX) return from + LOOK_STEP_PX;
    if (to < from - LOOK_STEP_PX) return from - LOOK_STEP_PX;
    return to;
}

// Glance somewhere for a second or two, then look ahead again for a while.
static void look_around(int64_t now_ms) {
    if (now_ms < s_next_look_ms) return;
    if (s_goal_x == 0 && s_goal_y == 0) {
        s_goal_x = rand() % 2 ? 14 : -14;
        s_goal_y = random_between(-6, 6);
        s_next_look_ms = now_ms + random_between(900, 2000);
    } else {
        s_goal_x = 0;
        s_goal_y = 0;
        s_next_look_ms = now_ms + random_between(3000, 8000);
    }
}

static int64_t next_sleepy_blink(int64_t now_ms) {
    return now_ms + random_between(SLEEPY_BLINK_GAP_MIN_MS, SLEEPY_BLINK_GAP_MAX_MS);
}

static void look_at(int x, int y) {
    s_goal_x = x;
    s_goal_y = y;
}

void offline_init(int64_t now_ms, uint32_t seed) {
    srand(seed);
    enter(OFFLINE_NO_LINK, now_ms);  // the first thing it does is look for its brain
    s_active_ms = now_ms;
    s_connected = false;
    s_look_x = s_look_y = s_goal_x = s_goal_y = 0;
    s_next_look_ms = now_ms + 3000;
}

void offline_show_no_link(int64_t now_ms) {
    if (s_state != OFFLINE_ASLEEP) enter(OFFLINE_NO_LINK, now_ms);
}

offline_state_t offline_update(int64_t now_ms, bool poked, bool connected,
                               face_pose_t *out_pose) {
    if (poked) s_active_ms = now_ms;
    if (s_connected && !connected) offline_show_no_link(now_ms);
    s_connected = connected;

    int64_t in_state_ms = now_ms - s_state_ms;
    int64_t quiet_ms = now_ms - s_active_ms;
    switch (s_state) {
        case OFFLINE_AWAKE:
            if (quiet_ms >= SLEEPY_AFTER_MS) {
                enter(OFFLINE_SLEEPY, now_ms);
                s_next_blink_ms = next_sleepy_blink(now_ms);
            }
            break;
        case OFFLINE_SLEEPY:
            if (poked) enter(OFFLINE_AWAKE, now_ms);
            else if (quiet_ms >= ASLEEP_AFTER_MS) enter(OFFLINE_ASLEEP, now_ms);
            break;
        case OFFLINE_ASLEEP:
            if (poked) enter(OFFLINE_STARTLED, now_ms);
            break;
        case OFFLINE_STARTLED:
            if (in_state_ms >= STARTLED_MS) {
                enter(connected ? OFFLINE_AWAKE : OFFLINE_NO_LINK, now_ms);
            }
            break;
        case OFFLINE_NO_LINK:
            if (connected || in_state_ms >= NO_LINK_MS) enter(OFFLINE_AWAKE, now_ms);
            break;
    }

    face_pose_t pose = {0};
    switch (s_state) {
        case OFFLINE_AWAKE:
            look_around(now_ms);
            break;
        case OFFLINE_NO_LINK:
            look_at(12, -8);
            pose.mouth = FACE_MOUTH_FLAT;
            pose.sign = FACE_SIGN_NO_LINK;
            break;
        case OFFLINE_SLEEPY:
            look_at(0, 0);
            if (now_ms >= s_next_blink_ms + SLEEPY_BLINK_MS) {
                s_next_blink_ms = next_sleepy_blink(now_ms);
            }
            pose.eyes = now_ms >= s_next_blink_ms ? FACE_EYES_CLOSED : FACE_EYES_HALF;
            pose.mouth = FACE_MOUTH_FLAT;
            break;
        case OFFLINE_ASLEEP:
            look_at(0, 0);
            pose.eyes = FACE_EYES_CLOSED;
            pose.mouth = FACE_MOUTH_SMALL;
            pose.sign = FACE_SIGN_SLEEP;
            pose.sign_step = (int)((now_ms - s_state_ms) / SNORE_STEP_MS % 4);
            break;
        case OFFLINE_STARTLED:
            look_at(0, 0);
            pose.eyes = FACE_EYES_WIDE;
            pose.mouth = FACE_MOUTH_SMALL;
            break;
    }
    s_look_x = step_toward(s_look_x, s_goal_x);
    s_look_y = step_toward(s_look_y, s_goal_y);
    pose.look_x = s_look_x;
    pose.look_y = s_look_y;
    *out_pose = pose;
    return s_state;
}

const char *offline_state_name(offline_state_t state) {
    switch (state) {
        case OFFLINE_AWAKE: return "awake";
        case OFFLINE_NO_LINK: return "no link";
        case OFFLINE_SLEEPY: return "sleepy";
        case OFFLINE_ASLEEP: return "asleep";
        case OFFLINE_STARTLED: return "startled";
    }
    return "?";
}
