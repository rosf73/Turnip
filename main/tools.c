#include "tools.h"

#include <stddef.h>

#include "display.h"
#include "esp_log.h"
#include "lottery.h"
#include "wifi_setup.h"

#define ROWS 2
#define COLUMNS 2

#define CENTER 120
#define SPACING 50  // from the middle of the screen to the middle of a place
#define PLACE_R 38
#define FOCUS_R 44
#define FOCUS_THICK 6

// What a tool has to offer to be in the menu.
typedef struct {
    char name;  // for the PC, see pc/server.py
    void (*draw_icon)(int cx, int cy);
    void (*start)(const uint8_t *data, size_t length);  // what the PC sent, or nothing
    void (*stop)(void);
    bool (*running)(void);
    void (*update)(int64_t now_ms);  // draws over the whole screen
} tool_t;

static void start_lottery(const uint8_t *data, size_t length) {
    lottery_start(length == LOTTERY_BALLS ? data : NULL);
}

static const tool_t s_lottery = {'l', lottery_draw_icon, start_lottery, lottery_stop,
                                 lottery_running, lottery_update};

static void start_wifi_setup(const uint8_t *data, size_t length) {
    wifi_setup_start();
}

static const tool_t s_wifi_setup = {'w', wifi_setup_draw_icon, start_wifi_setup, wifi_setup_stop,
                                    wifi_setup_running, wifi_setup_update};

// NULL is an empty place. The first one must not be empty.
static const tool_t *const s_places[ROWS][COLUMNS] = {
    {&s_lottery, &s_wifi_setup},
    {NULL, NULL},
};

static const char *TAG = "tools";
static bool s_active;
static const tool_t *s_running;  // NULL while the menu is shown
static bool s_only_tool;         // started without the menu, so it ends without it
static int s_row, s_column;
static bool s_menu_drawn;

void tools_enter(void) {
    s_active = true;
    s_running = NULL;
    s_only_tool = false;
    s_row = 0;
    s_column = 0;
    s_menu_drawn = false;
    ESP_LOGI(TAG, "quick tool mode");
}

static void start_focused(const uint8_t *data, size_t length) {
    s_running = s_places[s_row][s_column];
    s_running->start(data, length);
}

void tools_open(const uint8_t *request, size_t length) {
    tools_enter();
    if (length == 0) return;
    for (int row = 0; row < ROWS; row++) {
        for (int column = 0; column < COLUMNS; column++) {
            const tool_t *tool = s_places[row][column];
            if (tool == NULL || tool->name != (char)request[0]) continue;
            s_row = row;
            s_column = column;
            s_only_tool = true;
            start_focused(request + 1, length - 1);
            return;
        }
    }
}

bool tools_active(void) {
    return s_active;
}

static void leave(void) {
    if (s_running != NULL) s_running->stop();
    s_running = NULL;
    s_active = false;
    ESP_LOGI(TAG, "friend mode");
}

// Stays where it is at the edge and next to an empty place.
static void move_focus(int down, int right) {
    int row = s_row + down, column = s_column + right;
    if (row < 0 || row >= ROWS || column < 0 || column >= COLUMNS) return;
    if (s_places[row][column] == NULL) return;
    s_row = row;
    s_column = column;
    s_menu_drawn = false;
}

void tools_button(remote_button_t button) {
    if (!s_active) return;
    if (button == REMOTE_MOUSE) {
        leave();
        return;
    }
    if (s_running != NULL) return;
    switch (button) {
        case REMOTE_UP: move_focus(-1, 0); break;
        case REMOTE_DOWN: move_focus(1, 0); break;
        case REMOTE_LEFT: move_focus(0, -1); break;
        case REMOTE_RIGHT: move_focus(0, 1); break;
        case REMOTE_PATH:
            start_focused(NULL, 0);
            break;
        default: break;
    }
}

static void draw_menu(void) {
    display_fill(display_rgb(0, 0, 0));
    for (int row = 0; row < ROWS; row++) {
        for (int column = 0; column < COLUMNS; column++) {
            int x = CENTER + (column * 2 - 1) * SPACING;
            int y = CENTER + (row * 2 - 1) * SPACING;
            display_fill_ellipse(x, y, PLACE_R, PLACE_R, display_rgb(64, 64, 72));
            if (s_places[row][column] != NULL) s_places[row][column]->draw_icon(x, y);
            if (row == s_row && column == s_column) {
                display_draw_arc(x, y, FOCUS_R, FOCUS_R, 0, 360, FOCUS_THICK,
                                 display_rgb(45, 176, 238));
            }
        }
    }
    display_flush();
}

void tools_update(int64_t now_ms) {
    if (!s_active) return;
    if (s_running != NULL) {
        s_running->update(now_ms);
        if (s_running->running()) return;
        if (s_only_tool) {  // it ended by itself: back to where it was started
            leave();
            return;
        }
        s_running = NULL;
        s_menu_drawn = false;
    }
    if (s_menu_drawn) return;
    s_menu_drawn = true;
    draw_menu();
}
