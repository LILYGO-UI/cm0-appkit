#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <poll.h>

#define LV_LOG_ERROR(...) ((void)0)
typedef struct { int fd, drm_event_ctx; void *req; bool scanout_failed; } drm_dev_t;
typedef struct { drm_dev_t *driver; } lv_display_t;
static drm_dev_t *lv_display_get_driver_data(lv_display_t *display) { return display->driver; }
static uint32_t now;
static int polls, events;
static drm_dev_t driver;
enum scenario { FLIP, NO_EVENT, INTERRUPTS, UNRELATED_EVENTS, HANGUP, READ_ERROR };
static enum scenario scenario;
static uint32_t tick_get_cb(void) { return now; }

static int fake_poll(struct pollfd *fds, nfds_t count, int timeout)
{
    assert(fds->fd == driver.fd && count == 1 && fds->events == POLLIN);
    assert(timeout > 0 && timeout <= 1000);
    ++polls;
    assert(polls <= 4);
    now += timeout < 250 ? (unsigned)timeout : 250;
    if(scenario == INTERRUPTS) { errno = EINTR; return -1; }
    if(scenario == NO_EVENT) return 0;
    fds->revents = scenario == HANGUP ? POLLHUP : POLLIN;
    return 1;
}
static int drmHandleEvent(int fd, int *ctx)
{
    assert(fd == driver.fd && ctx == &driver.drm_event_ctx);
    ++events;
    if(scenario == FLIP) driver.req = NULL;
    return scenario == READ_ERROR ? -1 : 0;
}
#define poll fake_poll
#include "wait.inc"

int main(void)
{
    lv_display_t display = { &driver };
    for(scenario = FLIP; scenario <= READ_ERROR; ++scenario) {
        now = UINT32_MAX - 200; /* include monotonic counter wraparound */
        polls = events = 0;
        driver = (drm_dev_t){ .fd = 7, .req = &display };
        drm_flush_wait(&display);
        assert(driver.scanout_failed == (scenario != FLIP));
        assert(driver.req == (scenario == FLIP ? NULL : &display));
        assert(polls == (scenario == INTERRUPTS || scenario == UNRELATED_EVENTS ? 4 : 1));
        assert(events == (scenario == UNRELATED_EVENTS ? 4 : scenario == FLIP || scenario == READ_ERROR ? 1 : 0));
        int attempts = polls;
        // The pending request stays owned by this display until fd teardown.
        drm_flush_wait(&display);
        assert(polls == attempts);
    }
    return 0;
}
