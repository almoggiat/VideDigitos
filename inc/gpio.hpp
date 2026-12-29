#pragma once

// A group of output pins on one GPIO chip.
// initial_values and values hold one 0/1 entry per pin, in the same order.
bool gpio_open(const char* chip_path, const unsigned int* pins,
               const int* initial_values, unsigned int count);
bool gpio_write(const int* values);
void gpio_close();
