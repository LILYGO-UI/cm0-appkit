#pragma once
#include <lvgl.h>
#include <cstdint>
#include <string>
#include <vector>

namespace lilygo_control {
struct Pixels {
    int width = 0, height = 0, rotation = 0;
    std::string source, format;
    std::vector<uint8_t> rgb;
};
bool capture(lv_display_t *display, Pixels &pixels);
}  // namespace lilygo_control
