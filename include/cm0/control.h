#ifndef LILYGO_UI_CONTROL_H
#define LILYGO_UI_CONTROL_H
#include <lvgl.h>
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

/* On-device, opt-in UI endpoint. Call poll only on the LVGL owning thread. */
typedef struct lilygo_ui_control lilygo_ui_control;
typedef struct {
    void *user;
    bool (*available)(void *user); /* Account, modal and foreground gate. */
    bool (*allow_target)(void *user, lv_obj_t *target);
    bool (*open_app)(void *user, const char *id);
    bool (*home)(void *user);
    bool (*swipe)(void *user, int x, int y, int to_x, int to_y);
    const char *(*target_app)(void *user, lv_obj_t *object);
} lilygo_ui_control_hooks;
lilygo_ui_control *lilygo_ui_control_create(const char *app_id, const lilygo_ui_control_hooks *hooks);
void lilygo_ui_control_poll(lilygo_ui_control *control);
void lilygo_ui_control_invalidate(lilygo_ui_control *control);
void lilygo_ui_control_destroy(lilygo_ui_control *control);
/* Changes to read-only descendants of this live display do not invalidate unrelated input.
 * The region, interactive controls, and sensitive descendants are still checked on every action. */
void lilygo_ui_control_live_display(lv_obj_t *object);
/* Mark a custom surface containing sensitive content. Hiding it re-enables control. */
void lilygo_ui_control_protect(lv_obj_t *object);
#ifdef __cplusplus
}
#endif
#endif
