// Wi-Fi: the one at home, or the hotspot of a phone when that is not there. The
// names and passwords are in wifi_secrets.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Starts connecting in the background and keeps trying. Returns false if
// wifi_secrets.h is missing or empty; Turnip then stays offline.
bool net_start(void);

// Waits until there is an IP address.
void net_wait(void);

// Whether this is the hotspot and not the Wi-Fi at home.
bool net_away(void);

// Address of the router, or of the phone, in network byte order. 0 if unknown.
uint32_t net_gateway(void);
