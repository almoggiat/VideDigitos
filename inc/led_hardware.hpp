#pragma once

#include "led_translation.hpp"

// Called by the LED thread when it starts and before it ends, so a restart
// by the watchdog also reopens the pins. All LEDs are off after both.
bool led_init();
void led_release();

// Keep the pixels lit for duration_ms by multiplexing without a pause.
// Call again immediately, because the LEDs are only lit during this call.
bool display_led(const LedPixels& pixels, int duration_ms);
