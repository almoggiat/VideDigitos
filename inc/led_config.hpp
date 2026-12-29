#pragma once

#include <array>
#include "led_translation.hpp"

// Existing timing defaults from the LED-thread design. Retain your own
// values if you have already changed them.
#ifndef LED_BLINK_PERIOD_MS
#define LED_BLINK_PERIOD_MS 1000
#endif
#ifndef LED_UNLOCKED_DURATION_MS
#define LED_UNLOCKED_DURATION_MS 2000
#endif
#ifndef LED_WRONG_PASSWORD_DURATION_MS
#define LED_WRONG_PASSWORD_DURATION_MS 2000
#endif
#ifndef LED_REFRESH_INTERVAL_MS
#define LED_REFRESH_INTERVAL_MS 10
#endif

namespace led_config {

struct LedPin {
    int matrix_pin; // Physical pin number on the LED matrix.
    int gpio;       // BCM GPIO offset on GPIO_CHIP; not Pi header pin number.
};

// The chip that has the header pins. Check with gpiodetect on the board:
// on a Pi 5 it is the one labelled pinctrl-rp1.
constexpr char GPIO_CHIP[] = "/dev/gpiochip0";
constexpr int PIXEL_TIME_US = 100; // each pixel is lit for two of these per cycle

// From the top pixel to the bottom one. Active high.
// Verify the order against the actual matrix.
constexpr std::array<LedPin, LED_PIXEL_COUNT> ANODES = {{
    {19, 5},
    {20, 17},
    {29, 6},
    {30, 26}
}};

// Shared by all four pixels. Active low.
constexpr LedPin GREEN_CATHODE = {25, 22};
constexpr LedPin RED_CATHODE = {12, 27};

} // namespace led_config
