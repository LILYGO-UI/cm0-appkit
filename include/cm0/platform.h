#ifndef LILYGO_UI_PLATFORM_H
#define LILYGO_UI_PLATFORM_H

/* Product defaults shared by the launcher and independently built apps.
 * CMake's LilyGoUI targets propagate the selected profile to every consumer.
 * LILYGO_UI_DEFAULT_MODEM_PATH is the board's nRF9151 AT serial port.
 * Keep this header free of LVGL types so boot tools can use it as well. */
#ifndef LILYGO_UI_PLATFORM_K230
#define LILYGO_UI_PLATFORM_K230 0
#endif
#ifndef LILYGO_UI_USE_DRM
#define LILYGO_UI_USE_DRM 1
#endif
#ifndef LILYGO_UI_USE_FBDEV
#define LILYGO_UI_USE_FBDEV 1
#endif

#if LILYGO_UI_PLATFORM_K230
#define LILYGO_UI_PLATFORM_NAME "k230"
#define LILYGO_UI_DEFAULT_INPUT_PATH "auto"
#define LILYGO_UI_DEFAULT_MODEM_PATH "/dev/ttyS1"
#define LILYGO_UI_DEFAULT_SYSFS_ROOT "/sys"
#define LILYGO_UI_DEFAULT_DEV_ROOT "/dev"
#define LILYGO_UI_DEFAULT_IIO_ROOT "/sys/bus/iio/devices"
#define LILYGO_UI_DEFAULT_I2C_DEV_ROOT "/dev"
#define LILYGO_UI_DEFAULT_PROC_ROOT "/proc"
#define LILYGO_UI_DEFAULT_CAMERA_CODEC_PATH_0 "/dev/video10"
#define LILYGO_UI_DEFAULT_CAMERA_CODEC_PATH_1 "/dev/video11"
#define LILYGO_UI_DEFAULT_REFRESH_PERIOD 16
#ifndef LILYGO_UI_COLOR_DEPTH
#define LILYGO_UI_COLOR_DEPTH 16
#endif
#else
#define LILYGO_UI_PLATFORM_NAME "cm0"
#define LILYGO_UI_DEFAULT_INPUT_PATH "/dev/input/by-path/platform-3f205000.i2c-event"
#define LILYGO_UI_DEFAULT_MODEM_PATH "/dev/ttyACM0"
#define LILYGO_UI_DEFAULT_SYSFS_ROOT "/sys"
#define LILYGO_UI_DEFAULT_DEV_ROOT "/dev"
#define LILYGO_UI_DEFAULT_IIO_ROOT "/sys/bus/iio/devices"
#define LILYGO_UI_DEFAULT_I2C_DEV_ROOT "/dev"
#define LILYGO_UI_DEFAULT_PROC_ROOT "/proc"
#define LILYGO_UI_DEFAULT_CAMERA_CODEC_PATH_0 "/dev/video10"
#define LILYGO_UI_DEFAULT_CAMERA_CODEC_PATH_1 "/dev/video11"
#define LILYGO_UI_DEFAULT_REFRESH_PERIOD 20
#ifndef LILYGO_UI_COLOR_DEPTH
#define LILYGO_UI_COLOR_DEPTH 32
#endif
#endif

/* Both current product profiles have a native 568 x 1232 display.
 * On a device DRM/fbdev still supplies the actual connected mode. */
#define LILYGO_UI_DEFAULT_WIDTH 568
#define LILYGO_UI_DEFAULT_HEIGHT 1232
#define LILYGO_UI_DEFAULT_DRM_PATH "/dev/dri/card0"
#define LILYGO_UI_DEFAULT_FBDEV_PATH "/dev/fb0"
#define LILYGO_UI_DEFAULT_ORIENTATION "portrait"

#if defined(CM0_APP_SIMULATOR) || defined(LAUNCHER_SIMULATOR)
#define LILYGO_UI_DEFAULT_DISPLAY_BACKEND "sdl"
#elif LILYGO_UI_USE_DRM
#define LILYGO_UI_DEFAULT_DISPLAY_BACKEND "drm"
#else
#define LILYGO_UI_DEFAULT_DISPLAY_BACKEND "fbdev"
#endif

#endif
