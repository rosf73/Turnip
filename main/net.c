#include "net.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "known_wifi.h"
#include "nvs_flash.h"

#define HAS_ADDRESS BIT0
#define NEXT_MS 100    // before trying the next network
#define RETRY_MS 3000  // before starting again with the first
#define ADDRESS_MS 20000       // for the router to give an address
#define LOOK_HOME_MS 300000    // between looks for the Wi-Fi at home
#define HOME_DBM (-75)         // weaker, it would soon be lost again

static const char *TAG = "net";
static EventGroupHandle_t s_events;
static TimerHandle_t s_retry;
static TimerHandle_t s_no_address;
static esp_netif_t *s_netif;

static atomic_int s_network;  // the one in use
static atomic_bool s_at_home;
static atomic_bool s_new;     // just registered
static atomic_bool s_paused;
static atomic_bool s_looking;     // for the Wi-Fi at home
static atomic_bool s_going_home;  // leaving this one for it
static atomic_bool s_moved;       // see net_take_moved()
static atomic_uint s_session;

static const char *place_name(void) {
    return atomic_load(&s_at_home) ? "home" : "other";
}

static void set_network(int network) {
    atomic_store(&s_network, network);
    atomic_store(&s_at_home, !strcmp(known_wifi(network)->name, known_wifi_home()));
}

static esp_err_t choose(int network) {
    wifi_config_t config = {0};
    strncpy((char *)config.sta.ssid, known_wifi(network)->name, sizeof(config.sta.ssid));
    strncpy((char *)config.sta.password, known_wifi(network)->password,
            sizeof(config.sta.password));
    set_network(network);
    return esp_wifi_set_config(WIFI_IF_STA, &config);
}

static void retry(TimerHandle_t timer) {
    if (atomic_load(&s_paused)) return;
    // Without an attempt no event would come to try again.
    if (esp_wifi_connect() != ESP_OK) xTimerChangePeriod(timer, pdMS_TO_TICKS(RETRY_MS), 0);
}

static void give_up(TimerHandle_t timer) {
    if (atomic_load(&s_paused) || xEventGroupGetBits(s_events) & HAS_ADDRESS) return;
    ESP_LOGW(TAG, "the %s Wi-Fi gives no address", place_name());
    esp_wifi_disconnect();  // on_event() goes on with the next one
}

static int find_known(const char *name) {
    for (int i = 0; i < known_wifi_count(); i++) {
        if (!strcmp(known_wifi(i)->name, name)) return i;
    }
    return -1;
}

// Tells which registered networks the robot can see, but not their names.
static void show_networks(void) {
    static wifi_ap_record_t found[20];
    uint16_t count = sizeof(found) / sizeof(found[0]);
    if (esp_wifi_scan_get_ap_records(&count, found) != ESP_OK) return;
    ESP_LOGI(TAG, "%d networks in range (2.4 GHz only)", count);
    for (int i = 0; i < count; i++) {
        int known = find_known((const char *)found[i].ssid);
        if (known < 0) continue;
        ESP_LOGI(TAG, "  number %d of the registered ones: channel %d, %d dBm", known + 1,
                 found[i].primary, found[i].rssi);
    }
}

// After a scan for the Wi-Fi at home.
static void go_home(void) {
    wifi_ap_record_t home;
    uint16_t count = 1;
    if (esp_wifi_scan_get_ap_records(&count, &home) != ESP_OK || count == 0) return;
    if (home.rssi < HOME_DBM || net_at_home()) return;
    if (!(xEventGroupGetBits(s_events) & HAS_ADDRESS)) return;  // on_event() is looking already
    ESP_LOGI(TAG, "home is in range (%d dBm), going there", home.rssi);
    atomic_store(&s_moved, true);
    atomic_store(&s_going_home, true);
    if (esp_wifi_disconnect() != ESP_OK) {
        atomic_store(&s_going_home, false);
        atomic_store(&s_moved, false);
    }
}

static void on_connected(void) {
    atomic_fetch_add(&s_session, 1);
    xEventGroupSetBits(s_events, HAS_ADDRESS);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (atomic_load(&s_paused) || known_wifi_count() == 0) return;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        bool was_up = xEventGroupClearBits(s_events, HAS_ADDRESS) & HAS_ADDRESS;
        int network = atomic_load(&s_network), next = (network + 1) % known_wifi_count();
        // 201: name not found, 15 or 202: wrong password
        ESP_LOGW(TAG, "no %s Wi-Fi (reason %d), trying again", place_name(), event->reason);
        xTimerStop(s_no_address, 0);
        atomic_store(&s_looking, false);
        int home = atomic_exchange(&s_going_home, false) ? find_known(known_wifi_home()) : -1;
        int wait_ms = !was_up && next > network ? NEXT_MS : RETRY_MS;
        if (home >= 0) {
            ESP_ERROR_CHECK_WITHOUT_ABORT(choose(home));
            wait_ms = NEXT_MS;
        } else if (!was_up && next != network) {
            // After a lost connection the same one gets another chance first.
            atomic_store(&s_new, false);
            ESP_ERROR_CHECK_WITHOUT_ABORT(choose(next));
        }
        xTimerChangePeriod(s_retry, pdMS_TO_TICKS(wait_ms), 0);  // also starts it
        static bool s_shown;
        if (event->reason == WIFI_REASON_NO_AP_FOUND && !s_shown) {
            s_shown = true;
            // Tries again after it.
            if (esp_wifi_scan_start(NULL, false) == ESP_OK) xTimerStop(s_retry, 0);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        if (atomic_exchange(&s_looking, false)) {
            go_home();
        } else {
            show_networks();
            xTimerStart(s_retry, 0);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        xTimerReset(s_no_address, 0);  // also starts it
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = data;
        xTimerStop(s_no_address, 0);
        ESP_LOGI(TAG, "connected to the %s Wi-Fi, address " IPSTR, place_name(),
                 IP2STR(&event->ip_info.ip));
        on_connected();
    }
}

void net_start(void) {
    s_events = xEventGroupCreate();
    s_retry = xTimerCreate("wifi retry", pdMS_TO_TICKS(RETRY_MS), pdFALSE, NULL, retry);
    s_no_address = xTimerCreate("wifi address", pdMS_TO_TICKS(ADDRESS_MS), pdFALSE, NULL, give_up);
    ESP_ERROR_CHECK(s_events && s_retry && s_no_address ? ESP_OK : ESP_ERR_NO_MEM);
    esp_log_level_set("wifi", ESP_LOG_WARN);  // it would log the name of the network

    // The Wi-Fi driver keeps its calibration in flash.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    known_wifi_load();
    if (known_wifi_count() == 0) ESP_LOGW(TAG, "no known Wi-Fi - staying offline");
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));  // known_wifi.c keeps the passwords
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    if (known_wifi_count() > 0) ESP_ERROR_CHECK(choose(0));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));  // saving power delays messages
}

void net_pause(void) {
    atomic_store(&s_paused, true);
    xEventGroupClearBits(s_events, HAS_ADDRESS);
    xTimerStop(s_retry, portMAX_DELAY);
    xTimerStop(s_no_address, portMAX_DELAY);
    atomic_store(&s_looking, false);
    atomic_store(&s_going_home, false);
    esp_wifi_scan_stop();
    esp_wifi_disconnect();
    // Bluetooth uses the same antenna and needs the pauses that this leaves.
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_ps(WIFI_PS_MIN_MODEM));
}

bool net_paused(void) {
    return atomic_load(&s_paused);
}

void net_resume(const char *name, const char *password) {
    int network = name ? known_wifi_add(name, password) : 0;
    atomic_store(&s_new, name != NULL);
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK_WITHOUT_ABORT(esp_wifi_set_ps(WIFI_PS_NONE));
    wifi_ap_record_t now;
    esp_netif_ip_info_t info;
    bool up = name && esp_wifi_sta_get_ap_info(&now) == ESP_OK && !strcmp((char *)now.ssid, name) &&
              esp_netif_get_ip_info(s_netif, &info) == ESP_OK && info.ip.addr != 0;
    if (up) {
        set_network(network);
        atomic_store(&s_paused, false);
        // From here on on_event() notices if it is lost; not before.
        if (esp_wifi_sta_get_ap_info(&now) == ESP_OK) {
            ESP_LOGI(TAG, "staying on the new %s Wi-Fi", place_name());
            on_connected();
            return;
        }
    }
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(100));  // on_event() must not take this for a failure
    atomic_store(&s_paused, false);
    if (known_wifi_count() == 0) return;
    ESP_ERROR_CHECK_WITHOUT_ABORT(choose(network));
    xTimerChangePeriod(s_retry, pdMS_TO_TICKS(NEXT_MS), portMAX_DELAY);
}

void net_wait(void) {
    xEventGroupWaitBits(s_events, HAS_ADDRESS, pdFALSE, pdTRUE, portMAX_DELAY);
}

bool net_at_home(void) {
    return atomic_load(&s_at_home);
}

bool net_may_be_home(void) {
    return net_at_home() || atomic_load(&s_new) || known_wifi_home()[0] == '\0';
}

void net_found_home(void) {
    if (net_at_home() || net_paused()) return;
    known_wifi_set_home(known_wifi(atomic_load(&s_network))->name);
    atomic_store(&s_at_home, true);
    ESP_LOGI(TAG, "this Wi-Fi is home");
}

void net_look_for_home(int64_t now_ms) {
    static int64_t s_next_ms;
    static uint32_t s_seen;  // the first look comes a while after connecting
    bool is_new = net_session() != s_seen;
    if (!is_new && now_ms < s_next_ms) return;
    s_seen = net_session();
    s_next_ms = now_ms + LOOK_HOME_MS;
    if (is_new) return;
    if (net_paused() || net_at_home() || known_wifi_home()[0] == '\0') return;
    if (!(xEventGroupGetBits(s_events) & HAS_ADDRESS)) return;
    wifi_scan_config_t scan = {.ssid = (uint8_t *)known_wifi_home()};
    atomic_store(&s_looking, true);
    if (esp_wifi_scan_start(&scan, false) != ESP_OK) atomic_store(&s_looking, false);
}

bool net_take_moved(void) {
    return atomic_exchange(&s_moved, false);
}

uint32_t net_session(void) {
    return atomic_load(&s_session);
}
