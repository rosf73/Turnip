#include "remote_actions.h"

#include "esp_log.h"
#include "link.h"
#include "tools.h"
#include "volume.h"

static const char *TAG = "remote";

static void on_up(void) {
    // TODO: move forward
}

static void on_right(void) {
    // TODO: turn right
}

static void on_down(void) {
    // TODO: move backward
}

static void on_left(void) {
    // TODO: turn left
}

static void on_path(void) {
    // TODO
}

static void on_mouse(void) {
    // TODO
}

static void on_volume_up(void) {
    volume_change(1);
}

static void on_volume_down(void) {
    volume_change(-1);
}

static void on_123_321(void) {
    tools_enter();
}

static void on_dance_1(void) {
    // TODO
}

static void on_dance_2(void) {
    // TODO
}

static void on_dance_3(void) {
    // TODO
}

static void on_song_1(void) {
    // TODO
}

static void on_song_2(void) {
    // TODO
}

static void on_song_3(void) {
    // TODO
}

static void on_voice_1(void) {
    // TODO
}

static void on_voice_2(void) {
    // TODO
}

static void on_voice_3(void) {
    // TODO
}

static void on_record(void) {
    link_talk();  // ask the PC to listen; without a PC nothing happens
}

void remote_actions_run(remote_button_t button) {
    ESP_LOGI(TAG, "button 0x%02X", button);
    switch (button) {
        case REMOTE_UP: on_up(); break;
        case REMOTE_RIGHT: on_right(); break;
        case REMOTE_DOWN: on_down(); break;
        case REMOTE_LEFT: on_left(); break;
        case REMOTE_PATH: on_path(); break;
        case REMOTE_MOUSE: on_mouse(); break;
        case REMOTE_VOLUME_UP: on_volume_up(); break;
        case REMOTE_VOLUME_DOWN: on_volume_down(); break;
        case REMOTE_123_321: on_123_321(); break;
        case REMOTE_DANCE_1: on_dance_1(); break;
        case REMOTE_DANCE_2: on_dance_2(); break;
        case REMOTE_DANCE_3: on_dance_3(); break;
        case REMOTE_SONG_1: on_song_1(); break;
        case REMOTE_SONG_2: on_song_2(); break;
        case REMOTE_SONG_3: on_song_3(); break;
        case REMOTE_VOICE_1: on_voice_1(); break;
        case REMOTE_VOICE_2: on_voice_2(); break;
        case REMOTE_VOICE_3: on_voice_3(); break;
        case REMOTE_RECORD: on_record(); break;
        default: ESP_LOGW(TAG, "unknown button"); break;
    }
}
