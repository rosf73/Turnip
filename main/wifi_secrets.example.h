// Copy this file to wifi_secrets.h and fill it in. wifi_secrets.h is never
// committed. The ESP32-S3 only supports 2.4 GHz Wi-Fi.
#pragma once

#define WIFI_SSID ""
#define WIFI_PASSWORD ""

// Used when the Wi-Fi at home is not there, in this order, after those registered
// with a phone (wifi_setup.h). Leave a name empty to
// skip it. From there Turnip reaches the PC through Tailscale; see "외부 연결" in
// docs/parts-and-roadmap.md.

// Another Wi-Fi with a name and a password, such as at work
#define SUB_SSID_1 ""
#define SUB_PASSWORD_1 ""

// The hotspot of a phone
#define AWAY_SSID ""
#define AWAY_PASSWORD ""

// Address of the PC, e.g. "192.168.0.10". Leave it empty to find the PC on the
// home Wi-Fi automatically.
#define SERVER_ADDRESS ""
