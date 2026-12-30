#include "wifi_setup.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_srp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "net.h"
#include "network_provisioning/manager.h"
#include "network_provisioning/scheme_ble.h"

#define DEVICE_NAME "PROV_turnip"  // the app lists only names with PROV_
#define USER_NAME "wifiprov"       // what the app uses without asking
#define SALT_LENGTH 16
#define CODE_DIGITS 6
#define WRONG_CODES 5     // so that nobody can try all the numbers
#define ATTEMPTS 3        // to connect to the new network

#define LIMIT_MS 300000   // for the whole registration
#define TRY_MS 60000      // for the new network, which may never give an address
#define WRONG_MS 2000     // how long a mistake is shown
#define RESULT_MS 4000
// The app asks every few seconds whether it worked.
#define TELL_APP_MS 10000
#define DRAW_MS 100

// Set for the task by the main loop and by the callbacks.
#define STOP BIT0
#define PHONE BIT1       // the phone knows the number
#define PHONE_GONE BIT2
#define WRONG_CODE BIT3
#define TRYING BIT4      // the phone sent a network
#define NO_WIFI BIT5     // which did not work
#define CONNECTED BIT6
#define ALL_EVENTS (STOP | PHONE | PHONE_GONE | WRONG_CODE | TRYING | NO_WIFI | CONNECTED)

typedef enum {
    VIEW_STARTING,
    VIEW_CODE,
    VIEW_WRONG_CODE,
    VIEW_TRYING,
    VIEW_NO_WIFI,
    VIEW_DONE,
    VIEW_FAILED,
} view_t;

static const char *TAG = "wifi_setup";
static EventGroupHandle_t s_events;
static bool s_open;             // the tool is on the screen
static bool s_launched;
static atomic_bool s_busy;      // the task exists, also a while after wifi_setup_stop()
static atomic_int s_view;
static atomic_bool s_phone;
static atomic_llong s_end_ms;   // when the time is up
static char s_code[CODE_DIGITS + 1];
static char s_name[33], s_password[65];  // from the phone; never log these

static int64_t now(void) {
    return esp_timer_get_time() / 1000;
}

static void on_setup(void *user, network_prov_cb_event_t event, void *data) {
    if (event == NETWORK_PROV_WIFI_CRED_RECV) {
        const wifi_sta_config_t *wifi = data;
        memcpy(s_name, wifi->ssid, sizeof(wifi->ssid));
        memcpy(s_password, wifi->password, sizeof(wifi->password));
        xEventGroupSetBits(s_events, TRYING);
    } else if (event == NETWORK_PROV_WIFI_CRED_FAIL) {
        xEventGroupSetBits(s_events, NO_WIFI);
    } else if (event == NETWORK_PROV_WIFI_CRED_SUCCESS) {
        xEventGroupSetBits(s_events, CONNECTED);
    }
}

static void on_phone(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == PROTOCOMM_TRANSPORT_BLE_EVENT) {
        if (id == PROTOCOMM_TRANSPORT_BLE_DISCONNECTED) xEventGroupSetBits(s_events, PHONE_GONE);
    } else if (id == PROTOCOMM_SECURITY_SESSION_SETUP_OK) {
        xEventGroupSetBits(s_events, PHONE);
    } else {
        xEventGroupSetBits(s_events, WRONG_CODE);
    }
}

static esp_err_t open_bluetooth(protocomm_security2_params_t *security) {
    char *salt = NULL, *verifier = NULL;
    int length = 0;
    esp_err_t err = esp_srp_gen_salt_verifier(USER_NAME, strlen(USER_NAME), s_code, CODE_DIGITS,
                                              &salt, SALT_LENGTH, &verifier, &length);
    if (err != ESP_OK) return err;
    *security = (protocomm_security2_params_t){
        .salt = salt, .salt_len = SALT_LENGTH, .verifier = verifier, .verifier_len = length};

    network_prov_mgr_config_t config = {
        .scheme = network_prov_scheme_ble,
        .scheme_event_handler = NETWORK_PROV_EVENT_HANDLER_NONE,  // Bluetooth may be needed again
        .app_event_handler = {.event_cb = on_setup},
        .network_prov_wifi_conn_cfg = {.wifi_conn_attempts = ATTEMPTS},
    };
    err = network_prov_mgr_init(config);
    if (err != ESP_OK) return err;
    network_prov_mgr_disable_auto_stop(100);
    return network_prov_mgr_start_provisioning(NETWORK_PROV_SECURITY_2, security, DEVICE_NAME,
                                               NULL);
}

// Shows it that long; returns true if the tool was left meanwhile.
static bool show(view_t view, int ms) {
    atomic_store(&s_view, view);
    return xEventGroupWaitBits(s_events, STOP, pdFALSE, pdFALSE, pdMS_TO_TICKS(ms)) & STOP;
}

// Returns true once the robot is connected to a new network.
static bool serve(void) {
    int wrong_codes = 0;
    bool trying = false;
    int64_t end_ms = atomic_load(&s_end_ms);
    atomic_store(&s_view, VIEW_CODE);
    while (now() < end_ms) {
        EventBits_t events = xEventGroupWaitBits(s_events, ALL_EVENTS, pdFALSE, pdFALSE,
                                                 pdMS_TO_TICKS(500));
        if (events & CONNECTED) return true;
        if (events & STOP) return false;
        xEventGroupClearBits(s_events, events & ALL_EVENTS);
        if (events & PHONE_GONE) atomic_store(&s_phone, false);
        if (events & PHONE) atomic_store(&s_phone, true);
        if (events & WRONG_CODE) {
            ESP_LOGW(TAG, "wrong number");
            if (++wrong_codes == WRONG_CODES) break;
            if (show(VIEW_WRONG_CODE, WRONG_MS)) return false;
            atomic_store(&s_view, VIEW_CODE);
        }
        if (events & TRYING) {
            ESP_LOGI(TAG, "trying the new Wi-Fi");
            trying = true;
            end_ms = now() + TRY_MS;
            atomic_store(&s_view, VIEW_TRYING);
        }
        if (events & NO_WIFI) {
            ESP_LOGW(TAG, "the new Wi-Fi does not work");
            trying = false;
            end_ms = atomic_load(&s_end_ms);
            // Ready for another password; the app asks for one.
            network_prov_mgr_reset_wifi_sm_state_on_failure();
            if (show(VIEW_NO_WIFI, WRONG_MS)) return false;
            atomic_store(&s_view, VIEW_CODE);
        }
    }
    show(trying ? VIEW_NO_WIFI : VIEW_FAILED, RESULT_MS);
    return false;
}

static void setup_task(void *arg) {
    net_pause();
    protocomm_security2_params_t security = {0};
    esp_err_t err = open_bluetooth(&security);
    bool added = false;
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "waiting for a phone, %u bytes of internal memory left",
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        atomic_store(&s_end_ms, now() + LIMIT_MS);
        added = serve();
        if (added) {
            ESP_LOGI(TAG, "the new Wi-Fi works");
            atomic_store(&s_view, VIEW_DONE);
            xEventGroupWaitBits(s_events, STOP | PHONE_GONE, pdFALSE, pdFALSE,
                                pdMS_TO_TICKS(TELL_APP_MS));
        }
    } else {
        ESP_LOGE(TAG, "no Bluetooth: %s", esp_err_to_name(err));
        show(VIEW_FAILED, RESULT_MS);
    }
    network_prov_mgr_deinit();
    free((char *)security.salt);
    free((char *)security.verifier);
    net_resume(added ? s_name : NULL, s_password);
    memset(s_password, 0, sizeof(s_password));
    ESP_LOGI(TAG, "Bluetooth off, %u bytes of stack left",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    atomic_store(&s_busy, false);
    vTaskDelete(NULL);
}

static void launch(void) {
    if (s_events == NULL) {
        s_events = xEventGroupCreate();
        ESP_ERROR_CHECK(s_events ? ESP_OK : ESP_ERR_NO_MEM);
        ESP_ERROR_CHECK(esp_event_handler_register(PROTOCOMM_TRANSPORT_BLE_EVENT,
                                                   ESP_EVENT_ANY_ID, on_phone, NULL));
        ESP_ERROR_CHECK(esp_event_handler_register(PROTOCOMM_SECURITY_SESSION_EVENT,
                                                   ESP_EVENT_ANY_ID, on_phone, NULL));
    }
    xEventGroupClearBits(s_events, ALL_EVENTS);
    for (int i = 0; i < CODE_DIGITS; i++) s_code[i] = '0' + esp_random() % 10;
    memset(s_name, 0, sizeof(s_name));
    memset(s_password, 0, sizeof(s_password));
    atomic_store(&s_phone, false);
    s_launched = true;
    atomic_store(&s_busy, true);
    if (xTaskCreate(setup_task, "wifi setup", 6144, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "no memory");
        atomic_store(&s_busy, false);
    }
}

void wifi_setup_start(void) {
    s_open = true;
    s_launched = false;
    atomic_store(&s_view, VIEW_STARTING);
}

void wifi_setup_stop(void) {
    s_open = false;
    if (atomic_load(&s_busy)) xEventGroupSetBits(s_events, STOP);
}

bool wifi_setup_running(void) {
    return s_open;
}

static void draw_bluetooth(int cx, int cy, int size, int thick, uint16_t color) {
    int half = size / 2;
    display_draw_line(cx, cy - size, cx, cy + size, thick, color);
    display_draw_line(cx, cy - size, cx + half, cy - half, thick, color);
    display_draw_line(cx + half, cy - half, cx - half, cy + half, thick, color);
    display_draw_line(cx, cy + size, cx + half, cy + half, thick, color);
    display_draw_line(cx + half, cy + half, cx - half, cy - half, thick, color);
}

// (cx, cy) is the dot at the bottom; bars from 0 to 3 are lit.
static void draw_wifi(int cx, int cy, int step, int thick, int bars, uint16_t color) {
    uint16_t dark = display_rgb(60, 60, 70);
    display_fill_ellipse(cx, cy, thick * 3 / 4, thick * 3 / 4, color);
    for (int i = 1; i <= 3; i++) {
        display_draw_arc(cx, cy, step * i, step * i, 225, 315, thick, i <= bars ? color : dark);
    }
}

static void draw_code(uint16_t color) {
    for (int i = 0; i < CODE_DIGITS; i++) {
        int x = 120 + (i * 2 - (CODE_DIGITS - 1)) * 15 + (i < CODE_DIGITS / 2 ? -7 : 7);
        display_draw_number(x, 138, s_code[i] - '0', 5, color);
    }
}

static void draw_view(view_t view, int64_t now_ms) {
    uint16_t blue = display_rgb(45, 176, 238), white = display_rgb(255, 255, 255);
    uint16_t red = display_rgb(255, 90, 90), green = display_rgb(110, 220, 110);
    uint16_t dark = display_rgb(60, 60, 70);
    int step = now_ms / 400 % 4;
    display_fill(display_rgb(0, 0, 0));
    switch (view) {
        case VIEW_STARTING:
            draw_bluetooth(120, 100, 36, 8, dark);
            for (int i = 0; i < 3; i++) {
                display_fill_ellipse(96 + i * 24, 172, 5, 5, i < step ? blue : dark);
            }
            break;
        case VIEW_CODE:
        case VIEW_WRONG_CODE: {
            int left = (atomic_load(&s_end_ms) - now_ms) * 360 / LIMIT_MS;
            if (left > 0) display_draw_arc(120, 120, 113, 113, 270, 270 + left, 6, dark);
            draw_bluetooth(120, 70, 28, 7, atomic_load(&s_phone) ? blue : dark);
            draw_code(view == VIEW_CODE ? white : red);
            break;
        }
        case VIEW_TRYING:
            draw_wifi(120, 155, 24, 12, step, blue);
            break;
        case VIEW_NO_WIFI:
            draw_wifi(120, 135, 24, 12, 3, dark);
            display_draw_line(104, 162, 136, 194, 10, red);
            display_draw_line(136, 162, 104, 194, 10, red);
            break;
        case VIEW_DONE:
            draw_wifi(120, 135, 24, 12, 3, blue);
            display_draw_line(100, 178, 114, 192, 10, green);
            display_draw_line(114, 192, 142, 164, 10, green);
            break;
        case VIEW_FAILED:
            draw_bluetooth(120, 90, 36, 8, dark);
            display_draw_line(104, 152, 136, 184, 10, red);
            display_draw_line(136, 152, 104, 184, 10, red);
            break;
    }
    display_flush();
}

void wifi_setup_update(int64_t now_ms) {
    static int64_t s_drawn_ms;
    if (!s_open) return;
    if (!atomic_load(&s_busy)) {
        if (s_launched) {  // it ended by itself
            s_open = false;
            return;
        }
        launch();
    }
    if (now_ms - s_drawn_ms < DRAW_MS) return;
    s_drawn_ms = now_ms;
    draw_view(atomic_load(&s_view), now_ms);
}

void wifi_setup_draw_icon(int cx, int cy) {
    draw_wifi(cx, cy + 17, 12, 7, 3, display_rgb(45, 176, 238));
}
