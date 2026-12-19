// Onboard RGB LED.
#pragma once

void led_init(void);

// level 0..1: dim blue when quiet, warm orange when loud.
void led_show_level(float level);
