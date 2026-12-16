#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define BUFFER_CNT 2
#define LV_USE_LINUX_DRM_GBM_BUFFERS 0
#define LV_DISPLAY_RENDER_MODE_DIRECT 0
#define LV_DISPLAY_RENDER_MODE_FULL 1
#define LV_DISPLAY_ROTATION_0 0
#define LV_UNUSED(x) (void)(x)
#define LV_ASSERT(x) assert(x)
#define LV_LOG_ERROR(...) ((void)0)
#define LV_LOG_TRACE(...) ((void)0)
typedef int lv_color_format_t;
typedef int lv_display_rotation_t;
typedef struct { int unused; } lv_area_t;
typedef struct { uint8_t *unaligned_data; } lv_draw_buf_t;
typedef struct { uint8_t *map; uint32_t pitch; } drm_buffer_t;
typedef struct {
    drm_buffer_t drm_bufs[2];
    drm_buffer_t *act_buf;
    unsigned int next_buf;
    bool scanout_failed;
} drm_dev_t;
typedef struct {
    drm_dev_t *driver;
    lv_draw_buf_t draw;
    bool last;
    int width, height, rotation, bytes_per_pixel;
} lv_display_t;
typedef struct { lv_display_t *display; } lv_event_t;

static unsigned commits, rotations;
static bool fail_commit;
static int last_commit_index;
static uint8_t expected[64];
static lv_display_t *current;
static lv_display_t *lv_event_get_current_target(lv_event_t *event) { return event->display; }
static void *lv_display_get_driver_data(lv_display_t *display) { return display->driver; }
static lv_draw_buf_t *lv_display_get_buf_active(lv_display_t *display) { return &display->draw; }
static int lv_display_get_render_mode(lv_display_t *display) { (void)display; return LV_DISPLAY_RENDER_MODE_FULL; }
static bool lv_display_flush_is_last(lv_display_t *display) { return display->last; }
static int lv_display_get_color_format(lv_display_t *display) { return display->bytes_per_pixel; }
static int lv_display_get_rotation(lv_display_t *display) { return display->rotation; }
static int lv_display_get_horizontal_resolution(lv_display_t *display) { return display->width; }
static int lv_display_get_vertical_resolution(lv_display_t *display) { return display->height; }
static uint32_t lv_color_format_get_size(lv_color_format_t format) { return format; }
static uint32_t lv_draw_buf_width_to_stride(int width, lv_color_format_t format) { return (width * format + 3U) & ~3U; }
static void lv_draw_sw_rotate(const void *source, void *destination, int width, int height,
                              uint32_t source_stride, uint32_t destination_stride,
                              int rotation, lv_color_format_t format)
{
    assert(source == current->draw.unaligned_data && rotation >= 1 && rotation <= 3);
    assert(width == current->width && height == current->height);
    assert(source_stride == lv_draw_buf_width_to_stride(width, format));
    assert(destination_stride == current->driver->act_buf->pitch);
    rotations++;
    memset(destination, 0x70 + rotation, destination_stride * height);
}
static int drm_dmabuf_set_plane(drm_dev_t *device, drm_buffer_t *buffer)
{
    // A completed copy must be visible before the atomic commit.
    for (int y = 0; y < current->height; y++) {
        if (!current->rotation) {
            assert(memcmp(buffer->map + y * buffer->pitch,
                          expected + y * lv_draw_buf_width_to_stride(current->width, current->bytes_per_pixel),
                          current->width * current->bytes_per_pixel) == 0);
            for (unsigned x = current->width * current->bytes_per_pixel; x < buffer->pitch; x++)
                assert(buffer->map[y * buffer->pitch + x] == 0xaa);
        } else {
            assert(buffer->map[y * buffer->pitch] == 0x70 + current->rotation);
        }
    }
    commits++;
    last_commit_index = buffer == &device->drm_bufs[0] ? 0 : 1;
    return fail_commit ? -1 : 0;
}
#include "active.inc"
#include "flush.inc"

int main(void)
{
    for (int bytes = 2; bytes <= 4; bytes += 2) {
        uint8_t drawing[64], scanout[2][96];
        memset(scanout, 0xaa, sizeof(scanout));
        memset(drawing, 0x3c, sizeof(drawing));
        memcpy(expected, drawing, sizeof(expected));
        drm_dev_t driver = {{{scanout[0], 32}, {scanout[1], 32}}, NULL, 0, false};
        lv_display_t display = {&driver, {drawing}, false, 5, 3, 0, bytes};
        lv_event_t event = {&display};
        current = &display;
        const unsigned start_commits = commits;
        for (int frame = 0; frame < 6; frame++) {
            drm_dmabuf_set_active_buf(&event);
            assert(driver.act_buf == &driver.drm_bufs[frame % 2]);
            assert(display.draw.unaligned_data != driver.act_buf->map);
            const unsigned next = driver.next_buf;
            drm_dmabuf_set_active_buf(&event);
            assert(driver.next_buf == next); // Multiple invalid areas keep one scanout.
            display.last = false;
            drm_flush(&display, NULL, drawing);
            assert(commits == start_commits + (unsigned)frame);
            display.last = true;
            drm_flush(&display, NULL, drawing);
            assert(!driver.act_buf && last_commit_index == frame % 2);
        }
        for (int rotation = 1; rotation <= 3; rotation++) {
            display.rotation = rotation;
            drm_dmabuf_set_active_buf(&event);
            drm_flush(&display, NULL, drawing);
            assert(!driver.act_buf);
        }
        fail_commit = true;
        drm_dmabuf_set_active_buf(&event);
        drm_buffer_t *pending = driver.act_buf;
        drm_flush(&display, NULL, drawing);
        assert(driver.scanout_failed && driver.act_buf == pending);
        unsigned attempts = commits;
        fail_commit = false;
        drm_flush(&display, NULL, drawing);
        assert(commits == attempts); // A new display must take ownership before another flip.
    }
    assert(rotations == 8); // Three rotated frames and the failed commit per pixel format.
    puts("RGB565/XRGB8888 staging, padded row copies, alternating scanout, rotation and failed commit teardown passed");
}
