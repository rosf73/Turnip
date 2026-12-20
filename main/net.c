#include "net.h"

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

#define HAS_ADDRESS BIT0
#define RETRY_MS 3000

static const char *TAG = "net";
static EventGroupHandle_t s_events;
static TimerHandle_t s_retry;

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
        xEventGroupClearBits(s_events, HAS_ADDRESS);
        // 201: name not found, 15 or 202: wrong password
        ESP_LOGW(TAG, "no Wi-Fi (reason %d), trying again", event->reason);
        static bool s_shown;
        if (event->reason == WIFI_REASON_NO_AP_FOUND && !s_shown) {
            s_shown = true;
            if (esp_wifi_scan_start(NULL, false) == ESP_OK) return;  // retries after it
        }
        xTimerStart(s_retry, 0);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        show_networks();
        xTimerStart(s_retry, 0);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = data;
        ESP_LOGI(TAG, "connected, address " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(s_events, HAS_ADDRESS);
    }
}

bool net_start(void) {
    if (strlen(WIFI_SSID) == 0) {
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
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));

    wifi_config_t config = {0};
    strncpy((char *)config.sta.ssid, WIFI_SSID, sizeof(config.sta.ssid));
    strncpy((char *)config.sta.password, WIFI_PASSWORD, sizeof(config.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));  // keep the password out of NVS
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));  // saving power delays messages
    return true;
}

void net_wait(void) {
    xEventGroupWaitBits(s_events, HAS_ADDRESS, pdFALSE, pdTRUE, portMAX_DELAY);
}
