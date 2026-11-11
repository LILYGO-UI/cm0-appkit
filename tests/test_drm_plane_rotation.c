#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LV_USE_LINUX_DRM_GBM_BUFFERS 0
#define LV_LOG_ERROR(...) ((void)0)
#define DRM_MODE_PAGE_FLIP_EVENT 1U
#define DRM_MODE_ATOMIC_NONBLOCK 2U
#define DRM_MODE_ATOMIC_ALLOW_MODESET 4U
#define DRM_MODE_ROTATE_0 1U

typedef struct {
    int fd;
    uint32_t width, height, crtc_id, blob_id;
    bool needs_modeset;
    void *req;
} drm_dev_t;
typedef struct { uint32_t fb_handle; } drm_buffer_t;

static bool has_rotation, fail_property, fail_commit, queued_rotation;
static unsigned hardware_rotation, requested_rotation, commits, frees;
static int request_storage;

static void *drmModeAtomicAlloc(void)
{
    queued_rotation = false;
    requested_rotation = 0;
    return &request_storage;
}

static void drmModeAtomicFree(void *request)
{
    assert(request == &request_storage);
    frees++;
}

static uint32_t get_plane_property_id(drm_dev_t *device, const char *name)
{
    assert(device && strcmp(name, "rotation") == 0);
    return has_rotation ? 39 : 0;
}

static int drm_add_plane_property(drm_dev_t *device, const char *name, uint64_t value)
{
    assert(device->req == &request_storage);
    if (strcmp(name, "rotation") == 0) {
        assert(has_rotation);
        if (fail_property) return -7;
        queued_rotation = true;
        requested_rotation = (unsigned)value;
    } else if (strcmp(name, "CRTC_W") == 0) {
        assert(value == 568);
    } else if (strcmp(name, "CRTC_H") == 0) {
        assert(value == 1232);
    }
    return 0;
}

static int drm_add_conn_property(drm_dev_t *device, const char *name, uint64_t value)
{
    assert(device && strcmp(name, "CRTC_ID") == 0 && value == 52);
    return 0;
}

static int drm_add_crtc_property(drm_dev_t *device, const char *name, uint64_t value)
{
    assert(device);
    assert((strcmp(name, "MODE_ID") == 0 && value == 60) ||
           (strcmp(name, "ACTIVE") == 0 && value == 1));
    return 0;
}

static int drmModeAtomicCommit(int fd, void *request, uint32_t flags, drm_dev_t *device)
{
    assert(fd == 17 && request == &request_storage && device->req == request);
    assert((flags & DRM_MODE_ATOMIC_ALLOW_MODESET) ==
           (device->needs_modeset ? DRM_MODE_ATOMIC_ALLOW_MODESET : 0));
    assert(queued_rotation == has_rotation);
    if (has_rotation) assert(requested_rotation == DRM_MODE_ROTATE_0);
    commits++;
    if (fail_commit) return -1;
    if (has_rotation) hardware_rotation = requested_rotation;
    return 0;
}

#include "commit.inc"

int main(void)
{
    drm_buffer_t buffer = {57};
    for (unsigned stale_rotation = 1; stale_rotation <= 8; stale_rotation *= 2) {
        drm_dev_t device = {17, 568, 1232, 52, 60, true, NULL};
        has_rotation = true;
        hardware_rotation = stale_rotation;
        assert(drm_dmabuf_set_plane(&device, &buffer) == 0);
        assert(hardware_rotation == DRM_MODE_ROTATE_0 && !device.needs_modeset);
        drmModeAtomicFree(device.req);
        device.req = NULL;
        // Handoff/recreation can restore another client's plane state.
        // Clear it on later frame commits as well, without requiring modeset.
        hardware_rotation = 8;
        assert(drm_dmabuf_set_plane(&device, &buffer) == 0);
        assert(hardware_rotation == DRM_MODE_ROTATE_0);
        drmModeAtomicFree(device.req);
    }

    drm_dev_t device = {17, 568, 1232, 52, 60, true, NULL};
    has_rotation = false;
    assert(drm_dmabuf_set_plane(&device, &buffer) == 0 && !queued_rotation);
    drmModeAtomicFree(device.req);
    device.req = NULL;

    has_rotation = true;
    fail_property = true;
    device.needs_modeset = true;
    hardware_rotation = 8;
    unsigned previous_commits = commits;
    unsigned previous_frees = frees;
    assert(drm_dmabuf_set_plane(&device, &buffer) == -7);
    assert(commits == previous_commits && frees == previous_frees + 1);
    assert(!device.req && device.needs_modeset && hardware_rotation == 8);

    fail_property = false;
    fail_commit = true;
    assert(drm_dmabuf_set_plane(&device, &buffer) == -1);
    assert(!device.req && device.needs_modeset && hardware_rotation == 8);
    fail_commit = false;
    assert(drm_dmabuf_set_plane(&device, &buffer) == 0);
    assert(hardware_rotation == DRM_MODE_ROTATE_0 && !device.needs_modeset);
    drmModeAtomicFree(device.req);
    puts("Inherited DRM rotation reset, optional property and atomic failure/retry passed");
}
