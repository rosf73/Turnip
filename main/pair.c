#include "pair.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "psa/crypto.h"

#define HEADER 3  // as in link.c
#define RANDOM 16
#define PROOF 32
#define KEY 32
#define LIMIT_MS 5000

extern const uint8_t key_start[] asm("_binary_link_key_start");

static const char *TAG = "pair";

// Works out what only someone with the key can: the HMAC of who + both.
static bool prove(const char *who, const uint8_t both[2 * RANDOM], uint8_t out[PROOF]) {
    uint8_t text[8 + 2 * RANDOM];
    size_t who_length = strlen(who), length = 0;
    memcpy(text, who, who_length);
    memcpy(text + who_length, both, 2 * RANDOM);

    psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attributes, PSA_KEY_TYPE_HMAC);
    psa_set_key_algorithm(&attributes, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_key_id_t key;
    if (psa_crypto_init() != PSA_SUCCESS ||
        psa_import_key(&attributes, key_start, KEY, &key) != PSA_SUCCESS) {
        return false;
    }
    psa_status_t status = psa_mac_compute(key, PSA_ALG_HMAC(PSA_ALG_SHA_256), text,
                                          who_length + 2 * RANDOM, out, PROOF, &length);
    psa_destroy_key(key);
    return status == PSA_SUCCESS && length == PROOF;
}

static bool say(int sock, const uint8_t *data, size_t length) {
    uint8_t out[HEADER + PROOF] = {'H', length, 0};
    memcpy(out + HEADER, data, length);
    return send(sock, out, HEADER + length, 0) == (int)(HEADER + length);
}

static bool hear(int sock, uint8_t *data, size_t length) {
    uint8_t in[HEADER + RANDOM + PROOF];
    size_t have = 0, total = HEADER + length;
    int64_t end_us = esp_timer_get_time() + LIMIT_MS * 1000;
    while (have < total && esp_timer_get_time() < end_us) {
        int n = recv(sock, in + have, total - have, 0);
        if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) return false;
        if (n > 0) have += n;
    }
    if (have < total || in[0] != 'H' || in[1] != length || in[2] != 0) return false;
    memcpy(data, in + HEADER, length);
    return true;
}

bool pair_check(int sock) {
    uint8_t both[2 * RANDOM], answer[RANDOM + PROOF], expected[PROOF], ours[PROOF];
    esp_fill_random(both, RANDOM);
    if (!say(sock, both, RANDOM) || !hear(sock, answer, sizeof(answer))) {
        ESP_LOGW(TAG, "no answer - is pc/server.py up to date?");
        return false;
    }
    memcpy(both + RANDOM, answer, RANDOM);
    if (!prove("pc", both, expected) || !prove("robot", both, ours)) {
        ESP_LOGE(TAG, "could not use the key");
        return false;
    }
    uint8_t different = 0;
    for (int i = 0; i < PROOF; i++) different |= expected[i] ^ answer[RANDOM + i];
    if (different) {
        ESP_LOGW(TAG, "refused a PC with another key");
        return false;
    }
    return say(sock, ours, PROOF);
}
