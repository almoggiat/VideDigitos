#include "gpio.hpp"

#include <gpiod.h>
#include <cstdio>

// Uses the libgpiod 1.x API (Buildroot package BR2_PACKAGE_LIBGPIOD).
// BR2_PACKAGE_LIBGPIOD2 has a different, incompatible API.

static struct gpiod_chip* chip = nullptr;
static struct gpiod_line_bulk lines;

bool gpio_open(const char* chip_path, const unsigned int* pins,
               const int* initial_values, unsigned int count)
{
    chip = gpiod_chip_open(chip_path);

    if (chip == nullptr)
    {
        perror("Failed to open GPIO chip");
        return false;
    }

    // libgpiod does not modify the offsets, but takes them as non-const.
    if (gpiod_chip_get_lines(
            chip,
            const_cast<unsigned int*>(pins),
            count,
            &lines) == -1 ||
        gpiod_line_request_bulk_output(
            &lines,
            "embproj",
            initial_values) == -1)
    {
        perror("Failed to request GPIO pins");
        gpio_close();
        return false;
    }

    return true;
}

bool gpio_write(const int* values)
{
    if (gpiod_line_set_value_bulk(&lines, values) == -1)
    {
        perror("Failed to write GPIO pins");
        return false;
    }

    return true;
}

void gpio_close()
{
    if (chip != nullptr)
    {
        // Also releases the requested pins.
        gpiod_chip_close(chip);
        chip = nullptr;
    }
}
