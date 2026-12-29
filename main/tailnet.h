// The way to the PC when Turnip is not at home: Tailscale, an encrypted network
// between one's own devices.
//
// The first time, a link appears in the log: open it and log in to add Turnip.
// Its keys stay in flash (NVS), so once is enough.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Call when there is Wi-Fi away from home, again and again: it starts Tailscale
// in the background the first time and follows changes of the network. It then
// stays on, as it is not needed at home but does no harm there.
void tailnet_use(void);

// Writes the addresses of the other devices that are online, in network byte
// order, and returns how many there are. 0 while not connected.
size_t tailnet_devices(uint32_t *out, size_t max);
