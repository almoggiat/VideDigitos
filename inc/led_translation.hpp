#pragma once

#include <array>
#include <cstdint>

#define LED_PIXEL_COUNT 4

enum Pixel : uint8_t
{
    O, // OFF
    R, // RED
    G, // GREEN
    Y  // YELLOW
};

// The value is shown in binary on the four pixels, so it must fit in 4 bits.
// It starts at 1 because 0 would be four red pixels, like the last digit of
// ENTER_PW_BEFORE_CHANGING.
enum class LedCommand
{
    MAIN_MENU_WITH_PW = 1,
    MAIN_MENU_NO_PW,
    ENTER_PW_BEFORE_CHANGING,
    ENTER_NEW_PW,
    ENTER_PW,
    UNLOCKED,
    ESC_MENU,
    CALIBRATION,
    CAMERA_ERROR,
    SYSTEM_ERROR,
    INCORRECT_PW
};

using LedPixels = std::array<Pixel, LED_PIXEL_COUNT>; // top to bottom

// True for the modes that show password progress instead of a binary value.
bool is_password_entry(LedCommand command);

// In password modes the current digit is returned lit. The LED thread
// blinks it. one_color is the color of the binary 1 in all other modes.
LedPixels led_translation(
    LedCommand command,
    int password_index = 0,
    Pixel one_color = G
);
