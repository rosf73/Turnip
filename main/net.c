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
#include "freertos/timers.h"
#include "nvs_flash.h"

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#else
#include "wifi_secrets.example.h"
#endif

// Older copies of wifi_secrets.h do not have these.
#ifndef AWAY_SSID
#define AWAY_SSID ""
#define AWAY_PASSWORD ""
#endif
#ifndef SUB_SSID_1
#define SUB_SSID_1 ""
#define SUB_PASSWORD_1 ""
#endif

#define HAS_ADDRESS BIT0
#define NEXT_MS 100    // before trying the next network
#define RETRY_MS 3000  // before starting again with the first

static const char *TAG = "net";
static EventGroupHandle_t s_events;
static TimerHandle_t s_retry;
static esp_netif_t *s_netif;

static const struct {
    const char *place, *name, *password;
} s_networks[] = {
    [NET_HOME] = {"home", WIFI_SSID, WIFI_PASSWORD},
    [NET_SUB] = {"other", SUB_SSID_1, SUB_PASSWORD_1},
    [NET_HOTSPOT] = {"hotspot", AWAY_SSID, AWAY_PASSWORD},
};
#define NETWORKS ((int)(sizeof(s_networks) / sizeof(s_networks[0])))
static atomic_int s_network;  // the one in use
static atomic_uint s_session;

// Returns the next network that has a name, which may be the same one again, or
// -1 if none has.
static int next_network(int network) {
    for (int i = 1; i <= NETWORKS; i++) {
        int next = (network + i) % NETWORKS;
        if (strlen(s_networks[next].name) > 0) return next;
    }
    return -1;
}

static esp_err_t choose(int network) {
    wifi_config_t config = {0};
    strncpy((char *)config.sta.ssid, s_networks[network].name, sizeof(config.sta.ssid));
    strncpy((char *)config.sta.password, s_networks[network].password,
            sizeof(config.sta.password));
    atomic_store(&s_network, network);
    return esp_wifi_set_config(WIFI_IF_STA, &config);
}

static void retry(TimerHandle_t timer) {
    esp_wifi_connect();
}

// Lists what the robot can see, to compare with the name in wifi_secrets.h.
static void show_networks(void) {
    static wifi_ap_record_t found[20];
    uint16_t count = sizeof(found) / sizeof(found[0]);
    if (esp_wifi_scan_get_ap_records(&count, found) != ESP_OK) return;
    ESP_LOGI(TAG, "%d networks in range (2.4 GHz only):", count);
    for (int i = 0; i < count; i++) {
        ESP_LOGI(TAG, "  \"%s\" channel %d, %d dBm", (const char *)found[i].ssid,
                 found[i].primary, found[i].rssi);
    }
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *event = data;
        bool was_up = xEventGroupClearBits(s_events, HAS_ADDRESS) & HAS_ADDRESS;
        int network = atomic_load(&s_network), next = next_network(network);
        // 201: name not found, 15 or 202: wrong password
        ESP_LOGW(TAG, "no %s Wi-Fi (reason %d), trying again", s_networks[network].place,
                 event->reason);
        // After a lost connection the same one gets another chance first.
        if (!was_up && next != network) ESP_ERROR_CHECK_WITHOUT_ABORT(choose(next));
        int wait_ms = !was_up && next > network ? NEXT_MS : RETRY_MS;
        xTimerChangePeriod(s_retry, pdMS_TO_TICKS(wait_ms), 0);  // also starts it
        static bool s_shown;
        if (event->reason == WIFI_REASON_NO_AP_FOUND && !s_shown) {
            s_shown = true;
            // Tries again after it.
            if (esp_wifi_scan_start(NULL, false) == ESP_OK) xTimerStop(s_retry, 0);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        show_networks();
        xTimerStart(s_retry, 0);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = data;
        ESP_LOGI(TAG, "connected to the %s Wi-Fi, address " IPSTR, s_networks[net_place()].place,
                 IP2STR(&event->ip_info.ip));
        atomic_fetch_add(&s_session, 1);
        xEventGroupSetBits(s_events, HAS_ADDRESS);
    }
}

bool net_start(void) {
    int first = next_network(NETWORKS - 1);
    if (first < 0) {
        ESP_LOGW(TAG, "no Wi-Fi name in main/wifi_secrets.h - staying offline");
        return false;
    }
    s_events = xEventGroupCreate();
    s_retry = xTimerCreate("wifi retry", pdMS_TO_TICKS(RETRY_MS), pdFALSE, NULL, retry);
    ESP_ERROR_CHECK(s_events && s_retry ? ESP_OK : ESP_ERR_NO_MEM);

    // The Wi-Fi driver keeps its calibration in flash.
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_netif = esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));  // keep the password out of NVS
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(choose(first));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));  // saving power delays messages
    return true;
}

void net_wait(void) {
    xEventGroupWaitBits(s_events, HAS_ADDRESS, pdFALSE, pdTRUE, portMAX_DELAY);
}

net_place_t net_place(void) {
    return atomic_load(&s_network);
}

uint32_t net_session(void) {
    return atomic_load(&s_session);
}

uint32_t net_gateway(void) {
    esp_netif_ip_info_t info;
    return esp_netif_get_ip_info(s_netif, &info) == ESP_OK ? info.gw.addr : 0;
}
