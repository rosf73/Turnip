// Copy this file to wifi_secrets.h and fill it in. wifi_secrets.h is never
// committed. The ESP32-S3 only supports 2.4 GHz Wi-Fi.
#pragma once

#define WIFI_SSID ""
#define WIFI_PASSWORD ""

// The hotspot of a phone, for when Turnip is not at home. The phone passes
// everything on to the PC; see "외부 연결" in docs/parts-and-roadmap.md.
#define AWAY_SSID ""
#define AWAY_PASSWORD ""

// Address of the PC, e.g. "192.168.0.10". Leave it empty to find the PC on the
// home Wi-Fi automatically.
#define SERVER_ADDRESS ""
