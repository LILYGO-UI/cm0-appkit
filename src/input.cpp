#include <cm0/input.h>
#include "keyboard_device.h"
#include "pointer_device.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <dirent.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(CM0_APP_SIMULATOR)
#include <src/drivers/sdl/lv_sdl_keyboard.h>
#else
#include <linux/input.h>
#include <src/drivers/evdev/lv_evdev.h>
#endif

namespace {

#if !defined(CM0_APP_SIMULATOR)
bool has_key(const unsigned long *bits, size_t count, unsigned int key)
{
    const size_t word = key / (sizeof(unsigned long) * 8U);
    const unsigned int bit = key % (sizeof(unsigned long) * 8U);
    return word < count && (bits[word] & (1UL << bit)) != 0;
}

bool fd_is_tca8418_keyboard(int fd)
{
    char name[256] = {};
    if (ioctl(fd, EVIOCGNAME(sizeof(name)), name) < 0) return false;
    unsigned long bits[(KEY_MAX / (sizeof(unsigned long) * 8U)) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return false;
    return lilygo_input_detail::is_tca8418_keyboard(name, [&](unsigned int key) {
        return has_key(bits, sizeof(bits) / sizeof(bits[0]), key);
    });
}

std::vector<std::string> input_event_nodes()
{
    std::vector<std::string> event_nodes;
    DIR *dir = opendir("/dev/input");
    if (!dir) return event_nodes;

    struct dirent *entry;
    while ((entry = readdir(dir)) != nullptr) {
        if (strncmp(entry->d_name, "event", 5) == 0)
            event_nodes.emplace_back(entry->d_name);
    }
    closedir(dir);
    std::sort(event_nodes.begin(), event_nodes.end());
    return event_nodes;
}

int open_keyboard_fd()
{
    int result = -1;
    for (const std::string &event_node : input_event_nodes()) {
        char path[128];
        snprintf(path, sizeof(path), "/dev/input/%s", event_node.c_str());
        const int fd = open(path, O_RDONLY | O_NOCTTY | O_CLOEXEC);
        if (fd < 0) continue;
        if (fd_is_tca8418_keyboard(fd)) {
            result = fd;
            break;
        }
        close(fd);
    }
    return result;
}

lilygo_input_detail::pointer_axes pointer_axes_for_fd(int fd)
{
    auto read_pair = [fd](int x_code, int y_code) {
        lilygo_input_detail::pointer_axes axes;
        input_absinfo x{}, y{};
        if (ioctl(fd, EVIOCGABS(x_code), &x) == 0 &&
            ioctl(fd, EVIOCGABS(y_code), &y) == 0)
            axes = {x.minimum, y.minimum, x.maximum, y.maximum};
        return axes;
    };
    return lilygo_input_detail::pointer_calibration(
        read_pair(ABS_X, ABS_Y),
        read_pair(ABS_MT_POSITION_X, ABS_MT_POSITION_Y));
}

int open_pointer_fd()
{
    int selected = -1;
    int best_rank = 0;
    for (const std::string &event_node : input_event_nodes()) {
        const std::string path = "/dev/input/" + event_node;
        const int fd = open(path.c_str(), O_RDONLY | O_NOCTTY | O_CLOEXEC);
        if (fd < 0) continue;
        char name[256] = {};
        ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        unsigned long keys[(KEY_MAX / (sizeof(unsigned long) * 8U)) + 1] = {};
        unsigned long properties[(INPUT_PROP_MAX / (sizeof(unsigned long) * 8U)) + 1] = {};
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
        ioctl(fd, EVIOCGPROP(sizeof(properties)), properties);
        const int rank = lilygo_input_detail::pointer_rank(
            name, pointer_axes_for_fd(fd),
            has_key(keys, sizeof(keys) / sizeof(keys[0]), BTN_TOUCH),
            has_key(properties, sizeof(properties) / sizeof(properties[0]), INPUT_PROP_DIRECT),
            has_key(keys, sizeof(keys) / sizeof(keys[0]), BTN_TOOL_PEN));
        if (rank > best_rank) {
            if (selected >= 0) close(selected);
            selected = fd;
            best_rank = rank;
        } else {
            close(fd);
        }
    }
    return selected;
}
#endif

}  // namespace

extern "C" lv_indev_t *cm0_input_create_pointer(const char *path)
{
    if (!path || !path[0]) return nullptr;
#if defined(CM0_APP_SIMULATOR)
    (void)path;
    return lv_sdl_mouse_create();
#else
    const int fd = strcmp(path, "auto") == 0
                       ? open_pointer_fd()
                       : open(path, O_RDONLY | O_NOCTTY | O_CLOEXEC);
    if (fd < 0) return nullptr;
    const auto axes = pointer_axes_for_fd(fd);
    // lv_evdev_create_fd owns fd on success and closes it on failure.
    lv_indev_t *pointer = lv_evdev_create_fd(LV_INDEV_TYPE_POINTER, fd);
    if (pointer && axes.valid())
        lv_evdev_set_calibration(pointer, axes.min_x, axes.min_y,
                                axes.max_x, axes.max_y);
    return pointer;
#endif
}

extern "C" bool cm0_input_keyboard_present(void)
{
#if defined(CM0_APP_SIMULATOR)
    return true;
#else
    const int fd = open_keyboard_fd();
    if (fd < 0) return false;
    close(fd);
    return true;
#endif
}

extern "C" bool cm0_input_hardware_keyboard_present(void)
{
#if defined(CM0_APP_SIMULATOR)
    return false;
#else
    return cm0_input_keyboard_present();
#endif
}

extern "C" lv_indev_t *cm0_input_create_keyboard(bool *present)
{
    if (present) *present = false;
#if defined(CM0_APP_SIMULATOR)
    lv_indev_t *keyboard = lv_sdl_keyboard_create();
    if (keyboard && present) *present = true;
    return keyboard;
#else
    const int fd = open_keyboard_fd();
    if (fd < 0) return nullptr;
    lv_indev_t *keyboard = lv_evdev_create_fd(LV_INDEV_TYPE_KEYPAD, fd);
    if (keyboard && present) *present = true;
    return keyboard;
#endif
}
