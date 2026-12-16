#include "control_capture.hpp"
#include <algorithm>
#include <cstring>
#include <memory>
#if defined(__linux__) && LV_USE_LINUX_DRM && !defined(CM0_APP_SIMULATOR)
#include <dirent.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#endif

namespace lilygo_control {
namespace {
#if defined(__linux__) && LV_USE_LINUX_DRM && !defined(CM0_APP_SIMULATOR)
// Use only a DRM master already owned by this foreground process. Do not acquire or change the display.
int master_fd()
{
    struct stat card{};
    if (stat("/dev/dri/card0", &card) < 0) return -1;
    DIR *dir = opendir("/proc/self/fd");
    if (!dir) return -1;
    int found = -1;
    while (auto *entry = readdir(dir)) {
        char *end = nullptr;
        long fd   = strtol(entry->d_name, &end, 10);
        struct stat item{};
        if (*end || fd < 0 || fd > 0x7fffffff || fstat(int(fd), &item) || !S_ISCHR(item.st_mode) ||
            item.st_rdev != card.st_rdev)
            continue;
        if (drmIsMaster(int(fd)) == 1) {
            found = int(fd);
            break;
        }
    }
    closedir(dir);
    return found;
}
struct Frame {
    int fd, dma = -1;
    size_t size    = 0;
    void *map      = MAP_FAILED;
    drmModeFB2 *fb = nullptr;
    explicit Frame(int device) : fd(device)
    {
    }
    ~Frame()
    {
        if (map != MAP_FAILED) munmap(map, size);
        if (dma >= 0) close(dma);
        if (!fb) return;
        for (unsigned i = 0; i < 4; ++i) {
            if (fb->handles[i] && std::find(fb->handles, fb->handles + i, fb->handles[i]) == fb->handles + i)
                drmCloseBufferHandle(fd, fb->handles[i]);
        }
        drmModeFreeFB2(fb);
    }
};
bool scanout(Pixels &out)
{
    int fd = master_fd();
    if (fd < 0) return false;
    std::unique_ptr<drmModeRes, decltype(&drmModeFreeResources)> res(drmModeGetResources(fd), drmModeFreeResources);
    if (!res) return false;
    uint32_t id = 0, crtc_id = 0;
    for (int i = 0; i < res->count_crtcs; ++i) {
        std::unique_ptr<drmModeCrtc, decltype(&drmModeFreeCrtc)> c(drmModeGetCrtc(fd, res->crtcs[i]), drmModeFreeCrtc);
        if (c && c->mode_valid && c->buffer_id) {
            if (id || c->x || c->y) return false;
            id      = c->buffer_id;
            crtc_id = c->crtc_id;
        }
    }
    if (!id) return false;
    Frame frame(fd);
    auto *fb = frame.fb = drmModeGetFB2(fd, id);
    if (!fb || !fb->handles[0] || fb->handles[1] || fb->modifier || !fb->width || !fb->height ||
        uint64_t(fb->width) * fb->height > 2000000)
        return false;
    const bool short_color = fb->pixel_format == DRM_FORMAT_RGB565;
    if (!short_color && fb->pixel_format != DRM_FORMAT_XRGB8888 && fb->pixel_format != DRM_FORMAT_ARGB8888)
        return false;
    const uint64_t size = uint64_t(fb->pitches[0]) * fb->height + fb->offsets[0];
    if (size > 16 * 1024 * 1024 || fb->pitches[0] < fb->width * (short_color ? 2 : 4)) return false;
    frame.size = size;
    if (drmPrimeHandleToFD(fd, fb->handles[0], DRM_CLOEXEC, &frame.dma) == 0) {
        frame.map = mmap(nullptr, size, PROT_READ, MAP_SHARED, frame.dma, 0);
    } else {
        drm_mode_map_dumb mapping{};
        mapping.handle = fb->handles[0];
        if (drmIoctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &mapping)) return false;
        frame.map = mmap(nullptr, size, PROT_READ, MAP_SHARED, fd, mapping.offset);
    }
    if (frame.map == MAP_FAILED) return false;
    out.rgb.resize(size_t(fb->width) * fb->height * 3);
    dma_buf_sync sync{};
    sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ;
    if (frame.dma >= 0 && ioctl(frame.dma, DMA_BUF_IOCTL_SYNC, &sync) < 0) return false;
    auto *dst = out.rgb.data();
    for (unsigned y = 0; y < fb->height; ++y) {
        const auto *src = static_cast<uint8_t *>(frame.map) + fb->offsets[0] + size_t(y) * fb->pitches[0];
        for (unsigned x = 0; x < fb->width; ++x) {
            if (short_color) {
                uint16_t p;
                memcpy(&p, src, 2);
                src += 2;
                *dst++ = (((p >> 11) & 31) * 255 + 15) / 31;
                *dst++ = (((p >> 5) & 63) * 255 + 31) / 63;
                *dst++ = ((p & 31) * 255 + 15) / 31;
            } else {
                *dst++ = src[2];
                *dst++ = src[1];
                *dst++ = src[0];
                src += 4;
            }
        }
    }
    sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
    if (frame.dma >= 0 && ioctl(frame.dma, DMA_BUF_IOCTL_SYNC, &sync) < 0) return false;
    std::unique_ptr<drmModeCrtc, decltype(&drmModeFreeCrtc)> after(drmModeGetCrtc(fd, crtc_id), drmModeFreeCrtc);
    if (!after || after->buffer_id != id) return false;
    out.width  = fb->width;
    out.height = fb->height;
    out.source = "DRM primary scanout";
    out.format = short_color ? "RGB565" : fb->pixel_format == DRM_FORMAT_ARGB8888 ? "AR24" : "XR24";
    return true;
}
#endif
}  // namespace
bool capture(lv_display_t *display, Pixels &out)
{
    if (!display) return false;
    const int w = lv_display_get_horizontal_resolution(display), h = lv_display_get_vertical_resolution(display);
    if (w <= 0 || h <= 0 || uint64_t(w) * h > 2000000) return false;
#if defined(__linux__) && LV_USE_LINUX_DRM && !defined(CM0_APP_SIMULATOR)
    for (int attempt = 0; attempt < 2; ++attempt)
        if (scanout(out)) {
            out.rotation = (4 - int(lv_display_get_rotation(display))) % 4 * 90;
            if ((out.rotation % 180 ? out.height : out.width) == w &&
                (out.rotation % 180 ? out.width : out.height) == h)
                return true;
        }
#endif
#if LV_USE_SNAPSHOT
    out.width    = w;
    out.height   = h;
    out.rotation = 0;
    out.source   = "LVGL foreground layers";
    out.format   = "RGB888";
    out.rgb.assign(size_t(w) * h * 3, 0);
    for (auto *layer : {lv_display_get_screen_active(display), lv_display_get_layer_top(display),
                        lv_display_get_layer_sys(display)}) {
        if (!layer) return false;
        if (layer != lv_display_get_screen_active(display) && !lv_obj_get_child_count(layer)) continue;
        std::unique_ptr<lv_draw_buf_t, decltype(&lv_draw_buf_destroy)> buf(
            lv_snapshot_take(layer, LV_COLOR_FORMAT_ARGB8888), lv_draw_buf_destroy);
        if (!buf || int(buf->header.w) != w || int(buf->header.h) != h) return false;
        for (int y = 0; y < h; ++y) {
            const uint8_t *src = buf->data + size_t(y) * buf->header.stride;
            auto *dst          = out.rgb.data() + size_t(y) * w * 3;
            for (int x = 0; x < w; ++x, src += 4, dst += 3)
                for (int c = 0; c < 3; ++c) dst[c] = (src[2 - c] * src[3] + dst[c] * (255 - src[3]) + 127) / 255;
        }
    }
    return true;
#else
    return false;
#endif
}
}  // namespace lilygo_control
