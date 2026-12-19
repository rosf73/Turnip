// Onboard RGB LED.
#pragma once

#include <stdint.h>

void led_init(void);

// Steady dim blue.
void led_show_awake(void);

// Faint blue that slowly breathes in and out. now_ms: any running clock.
void led_show_sleep(int64_t now_ms);
