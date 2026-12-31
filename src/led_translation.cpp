#include "led_translation.hpp"
#include "threads.hpp"

static_assert(PASSWORD_LENGTH == LED_PIXEL_COUNT,
              "Each password digit needs its own pixel");

// Color of a password mode, or O for all other modes.
static Pixel password_color(LedCommand command)
{
    switch (command)
    {
        case LedCommand::ENTER_PW_BEFORE_CHANGING: return R;
        case LedCommand::ENTER_NEW_PW:             return Y;
        case LedCommand::ENTER_PW:                 return G;
        default:                                   return O;
    }
}

bool is_password_entry(LedCommand command)
{
    return password_color(command) != O;
}

LedPixels led_translation(
    LedCommand command,
    int password_index,
    Pixel one_color)
{
    LedPixels pixels{};

    const Pixel color = password_color(command);
    const int value = static_cast<int>(command);

    for (int i = 0; i < LED_PIXEL_COUNT; i++)
    {
        if (color != O)
        {
            // Confirmed digits and the current digit.
            pixels[i] = i <= password_index ? color : O;
        }
        else
        {
            // Binary value, MSB at the top.
            pixels[i] = (value >> (LED_PIXEL_COUNT - 1 - i)) & 1 ? one_color : R;
        }
    }

    return pixels;
}
