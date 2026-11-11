#include "../config/lv_conf.h"

#include <assert.h>
#include <string.h>

int main(void)
{
    assert(LILYGO_UI_DEFAULT_WIDTH == 568 && LILYGO_UI_DEFAULT_HEIGHT == 1232);
    assert(strcmp(LILYGO_UI_DEFAULT_DRM_PATH, "/dev/dri/card0") == 0);
    assert(strcmp(LILYGO_UI_DEFAULT_FBDEV_PATH, "/dev/fb0") == 0);
    assert(strcmp(LILYGO_UI_DEFAULT_ORIENTATION, "portrait") == 0);
#if LILYGO_UI_PLATFORM_K230
    assert(strcmp(LILYGO_UI_PLATFORM_NAME, "k230") == 0);
    assert(strcmp(LILYGO_UI_DEFAULT_INPUT_PATH, "auto") == 0);
    assert(strcmp(LILYGO_UI_DEFAULT_MODEM_PATH, "/dev/ttyS3") == 0);
    assert(LV_COLOR_DEPTH == 16 && LV_DEF_REFR_PERIOD == 16);
#else
    assert(strcmp(LILYGO_UI_PLATFORM_NAME, "cm0") == 0);
    assert(strcmp(LILYGO_UI_DEFAULT_INPUT_PATH,
                  "/dev/input/by-path/platform-3f205000.i2c-event") == 0);
    assert(strcmp(LILYGO_UI_DEFAULT_MODEM_PATH, "/dev/ttyACM0") == 0);
    assert(LV_COLOR_DEPTH == 32 && LV_DEF_REFR_PERIOD == 20);
#endif
#if defined(CM0_APP_SIMULATOR)
    assert(strcmp(LILYGO_UI_DEFAULT_DISPLAY_BACKEND, "sdl") == 0);
    assert(LV_USE_SDL && !LV_USE_LINUX_DRM && !LV_USE_LINUX_FBDEV && !LV_USE_EVDEV);
#else
    assert(!LV_USE_SDL && LV_USE_EVDEV && LV_USE_LINUX_FBDEV);
    assert(LV_LINUX_DRM_STAGING == LILYGO_UI_PLATFORM_K230);
#if LILYGO_UI_USE_DRM
    assert(strcmp(LILYGO_UI_DEFAULT_DISPLAY_BACKEND, "drm") == 0 && LV_USE_LINUX_DRM);
#else
    assert(strcmp(LILYGO_UI_DEFAULT_DISPLAY_BACKEND, "fbdev") == 0 && !LV_USE_LINUX_DRM);
#endif
#endif
}
