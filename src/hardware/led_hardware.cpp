#include "led_hardware.hpp"
#include "led_config.hpp"
#include "gpio.hpp"
#include "threads.hpp"

#include <time.h>
#include <array>

using namespace led_config;

// Pin order in every write: the anodes from top to bottom, green, red.
constexpr int GREEN_INDEX = LED_PIXEL_COUNT;
constexpr int RED_INDEX = LED_PIXEL_COUNT + 1;

using PinValues = std::array<int, LED_PIXEL_COUNT + 2>;

// Anodes are active high, cathodes are active low.
static PinValues all_off()
{
    PinValues values{};

    values[GREEN_INDEX] = 1;
    values[RED_INDEX] = 1;

    return values;
}

bool led_init()
{
    std::array<unsigned int, LED_PIXEL_COUNT + 2> pins{};

    for (int row = 0; row < LED_PIXEL_COUNT; row++)
    {
        pins[row] = ANODES[row].gpio;
    }

    pins[GREEN_INDEX] = GREEN_CATHODE.gpio;
    pins[RED_INDEX] = RED_CATHODE.gpio;

    return gpio_open(GPIO_CHIP, pins.data(), all_off().data(), pins.size());
}

void led_release()
{
    gpio_write(all_off().data());
    gpio_close();
}

bool display_led(const LedPixels& pixels, int duration_ms)
{
    const long long end_ms = monotonic_ms() + duration_ms;
    const struct timespec pixel_time = {0, PIXEL_TIME_US * 1000L};

    do
    {
        for (int row = 0; row < LED_PIXEL_COUNT; row++)
        {
            // Two equal parts per pixel. Red and green use both parts,
            // yellow uses one part for each color.
            for (int part = 0; part < 2; part++)
            {
                const Pixel pixel = pixels[row];
                PinValues values = all_off();

                if (pixel != O)
                {
                    const bool green =
                        pixel == G || (pixel == Y && part == 1);

                    values[row] = 1;
                    values[green ? GREEN_INDEX : RED_INDEX] = 0;
                }

                if (!gpio_write(values.data()))
                {
                    return false;
                }

                nanosleep(&pixel_time, nullptr);
            }
        }
    }
    while (monotonic_ms() < end_ms);

    return true;
}
