// The Wi-Fi networks that Turnip may use, in the order they are tried: the one at
// home, those registered with a phone (wifi_setup.h), newest first, and the one
// in wifi_secrets.h, if there is any.
#pragma once

typedef struct {
    char name[33], password[65];
} known_wifi_t;

// Call once, when the storage (NVS) is ready.
void known_wifi_load(void);

int known_wifi_count(void);

// index: 0 to known_wifi_count() - 1
const known_wifi_t *known_wifi(int index);

// Registers a network, also for after a restart. The same name gets the new
// password; with more than KNOWN_WIFI_SAVED the oldest is forgotten, but not the
// one at home. Changes the order, so nothing may be using the list meanwhile.
// Returns the index.
#define KNOWN_WIFI_SAVED 5
int known_wifi_add(const char *name, const char *password);

// Name of the network at home, where the PC is. Empty until it is known.
const char *known_wifi_home(void);

// Remembers it, also for after a restart. The order changes only then.
void known_wifi_set_home(const char *name);
