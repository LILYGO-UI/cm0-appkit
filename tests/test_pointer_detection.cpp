#include "../src/pointer_device.h"

#include <cassert>

int main()
{
    using namespace lilygo_input_detail;
    const pointer_axes absent{};
    const pointer_axes k230_mt{0, 0, 1060, 2400};
    const pointer_axes legacy{0, 0, 567, 1231};
    auto axes = pointer_calibration(absent, k230_mt);
    assert(axes.valid() && axes.max_x == 1060 && axes.max_y == 2400);
    assert(pointer_calibration(legacy, absent).max_x == 567);
    assert(pointer_calibration(legacy, k230_mt).max_x == 1060);
    assert(pointer_calibration(legacy, {0, 0, 1060, 0}).max_y == 1231);
    assert(!pointer_calibration(absent, {0, 0, 1060, 0}).valid());
    assert(!pointer_calibration({5, 5, 5, 5}, absent).valid());

    const int goodix = pointer_rank("goodix_ts", axes, true, true, false);
    assert(goodix > 0);
    assert(pointer_rank("GT9895", axes, true, true, false) == goodix);
    assert(pointer_rank("Goodix Berlin", axes, true, true, false) == goodix);
    assert(pointer_rank("USB touchscreen", legacy, true, true, false) < goodix);
    assert(pointer_rank("touchpad", legacy, true, false, false) <
           pointer_rank("USB touchscreen", legacy, true, true, false));
    assert(pointer_rank("accelerometer", legacy, false, false, false) == 0);
    assert(pointer_rank("goodix pen", axes, true, true, true) == 0);
    assert(pointer_rank("goodix_ts", absent, true, true, false) == 0);
    assert(pointer_rank("gpio-keys", absent, false, false, false) == 0);
}
