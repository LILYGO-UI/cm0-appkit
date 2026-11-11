#pragma once

#include <cctype>
#include <string>

namespace lilygo_input_detail {

struct pointer_axes {
    int min_x = 0;
    int min_y = 0;
    int max_x = 0;
    int max_y = 0;
    bool valid() const { return max_x > min_x && max_y > min_y; }
};

inline pointer_axes pointer_calibration(const pointer_axes &single_touch,
                                        const pointer_axes &multi_touch)
{
    // GT9895 reports only ABS_MT_POSITION_X/Y. Prefer that complete pair;
    // never combine one single-touch axis with one multitouch axis.
    return multi_touch.valid() ? multi_touch : single_touch;
}

inline int pointer_rank(const char *name, const pointer_axes &axes,
                        bool touch, bool direct, bool pen)
{
    // Accelerometers/gamepads also expose ABS_X/Y; an actual touch capability
    // is required. Leave a separate stylus event device for an explicit path.
    if (!axes.valid() || !touch || pen) return 0;
    std::string folded(name ? name : "");
    for (char &character : folded)
        character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    if (folded.find("goodix") != std::string::npos ||
        folded.find("gt9895") != std::string::npos)
        return 3;
    return direct ? 2 : 1;
}

}  // namespace lilygo_input_detail
