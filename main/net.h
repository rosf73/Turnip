// Home Wi-Fi. The name and password are in wifi_secrets.h.
#pragma once

#include <stdbool.h>

// Starts connecting in the background and keeps trying. Returns false if
// wifi_secrets.h is missing or empty; Turnip then stays offline.
bool net_start(void);

// Waits until there is an IP address.
void net_wait(void);
