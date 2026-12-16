#pragma once
// Host renderer tests use the device dispatcher in-process on the LVGL thread.
#ifdef CM0_APP_SIMULATOR
#include <cm0/control.h>
#include <cstdint>
#include <string>
#include <vector>

namespace lilygo_control::simulator {
struct Reply {
    std::string metadata;
    std::vector<uint8_t> rgb;
};
lilygo_ui_control *create(const char *app_id);
Reply request(lilygo_ui_control *control, const std::string &command);
// Read bounded commands on stdin and return metadata and RGB bytes to a host fixture.
void serve(lv_display_t *display, const char *app_id);
}  // namespace lilygo_control::simulator
#endif
