#include "tailnet.h"

#include <stdbool.h>
#include <string.h>

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "lwip/inet.h"
#include "microlink.h"
#include "net.h"

static const char *TAG = "tailnet";
static microlink_t *s_ml;
static uint32_t s_session;  // the Wi-Fi connection that it uses

static void start(void) {
    microlink_config_t config = {
        .device_name = "turnip",
        .enable_derp = true,
        .enable_stun = true,
        .enable_disco = true,
    };
    s_ml = microlink_init(&config);
    if (s_ml && microlink_start(s_ml) == ESP_OK) return;
    ESP_LOGE(TAG, "could not start Tailscale");
    microlink_destroy(s_ml);
    s_ml = NULL;  // tried again with the next call
}

static void show_login(void) {
    static char shown[MICROLINK_AUTH_URL_MAX], url[MICROLINK_AUTH_URL_MAX];
    if (microlink_get_auth_url(s_ml, url, sizeof(url)) != ESP_OK || !strcmp(url, shown)) return;
    strlcpy(shown, url, sizeof(shown));
    ESP_LOGW(TAG, "open this link and log in to add Turnip: %s", url);
}

void tailnet_use(void) {
    uint32_t session = net_session();
    if (!s_ml) {
        start();
    } else if (session != s_session) {
        microlink_rebind(s_ml);
    }
    s_session = session;
    if (!s_ml) return;

    static bool s_was_connected;
    bool connected = microlink_is_connected(s_ml);
    if (connected && !s_was_connected) {
        ESP_LOGI(TAG, "connected, %d KB of internal memory free",
                 (int)heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
    }
    s_was_connected = connected;
    if (!connected) show_login();
}

size_t tailnet_devices(uint32_t *out, size_t max) {
    if (!s_ml || !microlink_is_connected(s_ml)) return 0;
    size_t count = 0;
    for (int i = 0; i < microlink_get_peer_count(s_ml) && count < max; i++) {
        microlink_peer_info_t device;
        if (microlink_get_peer_info(s_ml, i, &device) == ESP_OK && device.online) {
            out[count++] = htonl(device.vpn_ip);
        }
    }
    return count;
}
