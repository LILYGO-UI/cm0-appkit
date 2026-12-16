#include "pinyin_input.h"
#include <cm0/app.h>
#include <cm0/control.h>
#include <cm0/input.h>
#include <cm0/platform.h>
#include <cm0/status_bar.h>
#include <src/core/lv_group_private.h>
#include <src/misc/lv_event_private.h>

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if defined(CM0_APP_SIMULATOR)
#include <SDL.h>
#include <src/drivers/sdl/lv_sdl_window.h>
#else
#if LV_USE_LINUX_DRM
#include <src/drivers/display/drm/lv_linux_drm.h>
#endif
#if LV_USE_LINUX_FBDEV
#include <src/drivers/display/fb/lv_linux_fbdev.h>
#endif
#include <src/drivers/evdev/lv_evdev.h>
#endif

typedef struct app_runtime_options {
  const char *app_id;
  const char *display_backend;
  const char *fbdev_path;
  const char *drm_path;
  int64_t drm_connector_id;
  const char *input_path;
  const char *orientation;
  int width;
  int height;
} app_runtime_options_t;

typedef struct app_exit_gesture {
  lv_indev_t *input;
  lv_point_t start;
  int32_t minimum_start_y;
  int32_t required_distance;
  bool tracking;
} app_exit_gesture_t;

typedef struct app_input_state {
  lv_indev_t *keyboard;
  lv_group_t *group;
  lv_obj_t *scope;
  lv_obj_t *navigation_region;
  lv_area_t navigation_origin;
  volatile sig_atomic_t *running;
  bool hardware_keyboard;
  bool focus_suppressed;
  // Device presence alone must not expose a focus ring on the first frame.
  bool focus_visible;
  bool esc_pressed;
  bool enter_pressed;
  bool space_pressed;
  uint32_t keyboard_scan_at;
  lilygo::input::PinyinInput ime;
} app_input_state_t;

static constexpr int32_t kExitGestureMinStartZone = 48;
static constexpr int32_t kExitGestureMaxStartZone = 96;
static constexpr int32_t kExitGestureMinDistance = 72;
static constexpr int32_t kExitGestureMaxDistance = 120;
static constexpr uint32_t kPageBackgroundColor = 0xf2f2f7;
static constexpr uint32_t kKeyboardScanInterval = 500;

static volatile sig_atomic_t app_running;
static volatile sig_atomic_t display_alive;

static uint32_t tick_ms(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint32_t)(now.tv_sec * 1000ULL +
                    (unsigned long long)now.tv_nsec / 1000000ULL);
}

static void lvgl_log(lv_log_level_t level, const char *message) {
  const char *level_name = level == LV_LOG_LEVEL_ERROR ? "error" : "warn";
  fprintf(stderr, "[appkit] [lvgl] [%s] %s", level_name,
          message ? message : "\n");
  if (message && message[0] && message[strlen(message) - 1] != '\n')
    fputc('\n', stderr);
}

static void stop_handler(int signal_number) {
  (void)signal_number;
  app_running = 0;
}

static void request_exit(void *user_data) {
  auto *running = static_cast<volatile sig_atomic_t *>(user_data);
  *running = 0;
}

static void collect_focusable(lv_obj_t *object, lv_group_t *group,
                              app_input_state_t *state);

static bool is_software_keyboard(lv_obj_t *object) {
  return object && lv_obj_has_class(object, &lv_keyboard_class);
}

static void hide_software_keyboards(lv_obj_t *object, lv_group_t *group) {
  if (!object) return;
  if (is_software_keyboard(object)) {
    /* LVGL represents all keys in this one button-matrix object. Only the
     * keyboard leaves the group; removing unrelated controls while walking
     * the tree can reenter this function through their focus callbacks. */
    if (group && lv_obj_get_group(object) == group) lv_group_remove_obj(object);
    lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
  }
  const uint32_t children = lv_obj_get_child_count(object);
  for (uint32_t index = 0; index < children; ++index) {
    lv_obj_t *child = lv_obj_get_child(object, static_cast<int32_t>(index));
    hide_software_keyboards(child, group);
  }
}

static lv_obj_t *bound_keyboard(lv_obj_t *object, lv_obj_t *textarea) {
  if (!object) return nullptr;
  if (is_software_keyboard(object) && lv_keyboard_get_textarea(object) == textarea) return object;
  for (uint32_t index = 0; index < lv_obj_get_child_count(object); ++index) {
    if (auto *keyboard = bound_keyboard(lv_obj_get_child(object, index), textarea)) return keyboard;
  }
  return nullptr;
}

static lv_obj_t *keyboard_for(lv_obj_t *textarea) {
  if (!textarea) return nullptr;
  for (auto *layer : {lv_screen_active(), lv_layer_bottom(), lv_layer_top(), lv_layer_sys()})
    if (auto *keyboard = bound_keyboard(layer, textarea)) return keyboard;
  return nullptr;
}

static bool notify_software_keyboard(lv_obj_t *textarea, lv_event_code_t code) {
  auto *keyboard = keyboard_for(textarea);
  if (!keyboard) return false;
  lv_obj_send_event(keyboard, code, nullptr);
  return true;
}

static bool object_hidden_in_tree(lv_obj_t *object) {
  for (lv_obj_t *current = object; current;
       current = lv_obj_get_parent(current)) {
    if (lv_obj_has_flag(current, LV_OBJ_FLAG_HIDDEN)) return true;
  }
  return false;
}

static bool object_disabled_in_tree(lv_obj_t *object) {
  for (lv_obj_t *current = object; current;
       current = lv_obj_get_parent(current)) {
    if (lv_obj_has_state(current, LV_STATE_DISABLED)) return true;
  }
  return false;
}

static void focus_scope_marker(lv_event_t *) {}
static void scroll_region_marker(lv_event_t *) {}

extern "C" void cm0_input_set_focus_scope(lv_obj_t *object) {
  if (object)
    lv_obj_add_event_cb(object, focus_scope_marker, LV_EVENT_DELETE, nullptr);
}

extern "C" void cm0_input_set_scroll_region(lv_obj_t *object) {
  if (!object) return;
  for (uint32_t i = 0; i < lv_obj_get_event_count(object); ++i) {
    if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(object, i)) ==
        scroll_region_marker)
      return;
  }
  lv_obj_add_event_cb(object, scroll_region_marker, LV_EVENT_DELETE, nullptr);
  lv_obj_add_flag(object, LV_OBJ_FLAG_SCROLL_WITH_ARROW);
}

static bool is_focus_scope(lv_obj_t *object) {
  for (uint32_t i = 0; i < lv_obj_get_event_count(object); ++i)
    if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(object, i)) == focus_scope_marker)
      return true;
  return false;
}

static bool is_scroll_region(lv_obj_t *object) {
  if (!object) return false;
  for (uint32_t i = 0; i < lv_obj_get_event_count(object); ++i)
    if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(object, i)) ==
        scroll_region_marker)
      return true;
  return false;
}

static bool in_scroll_region(lv_obj_t *object) {
  for (; object; object = lv_obj_get_parent(object))
    if (is_scroll_region(object)) return true;
  return false;
}

static bool scroll_region_overflows(lv_obj_t *object) {
  if (!is_scroll_region(object) ||
      !lv_obj_has_flag(object, LV_OBJ_FLAG_SCROLLABLE))
    return false;
  lv_obj_update_layout(object);
  const lv_dir_t direction = lv_obj_get_scroll_dir(object);
  return ((direction & LV_DIR_VER) &&
          lv_obj_get_scroll_top(object) + lv_obj_get_scroll_bottom(object) > 0) ||
         ((direction & LV_DIR_HOR) &&
          lv_obj_get_scroll_left(object) + lv_obj_get_scroll_right(object) > 0);
}

static lv_obj_t *next_tree_object(lv_obj_t *object) {
  if (lv_obj_get_child_count(object)) return lv_obj_get_child(object, 0);
  for (lv_obj_t *parent = lv_obj_get_parent(object); parent;
       object = parent, parent = lv_obj_get_parent(parent)) {
    const int32_t next = lv_obj_get_index(object) + 1;
    if (next < static_cast<int32_t>(lv_obj_get_child_count(parent)))
      return lv_obj_get_child(parent, next);
  }
  return nullptr;
}

static void add_scroll_region(lv_obj_t *object, lv_group_t *group) {
  lv_group_add_obj(group, object);
  // Standard widgets join the group during construction. Insert a discovered
  // region before its contents (or next sibling), rather than after all buttons.
  // Move the list node directly so ordering never fires focus/scroll callbacks.
  lv_obj_t *next = next_tree_object(object);
  while (next && lv_obj_get_group(next) != group) next = next_tree_object(next);
  if (!next) return;
  lv_obj_t **region_node = nullptr;
  lv_obj_t **next_node = nullptr;
  for (auto **entry = static_cast<lv_obj_t **>(lv_ll_get_head(&group->obj_ll));
       entry;
       entry = static_cast<lv_obj_t **>(lv_ll_get_next(&group->obj_ll, entry))) {
    if (*entry == object) region_node = entry;
    if (*entry == next) next_node = entry;
  }
  if (region_node && next_node)
    lv_ll_move_before(&group->obj_ll, region_node, next_node);
}

static lv_obj_t *find_focus_scope(lv_obj_t *object) {
  if (!object || object_hidden_in_tree(object)) return nullptr;
  for (int32_t i = static_cast<int32_t>(lv_obj_get_child_count(object)) - 1;
       i >= 0; --i) {
    if (auto *scope = find_focus_scope(lv_obj_get_child(object, i))) return scope;
  }
  return is_focus_scope(object) ? object : nullptr;
}

static bool in_focus_scope(lv_obj_t *object, const app_input_state_t *state) {
  if (!state->scope) return true;
  for (lv_obj_t *current = object; current; current = lv_obj_get_parent(current))
    if (current == state->scope) return true;
  return false;
}

static bool focus_candidate(lv_obj_t *object, const app_input_state_t *state) {
  return object && lv_obj_is_valid(object) && !object_hidden_in_tree(object) &&
      !object_disabled_in_tree(object) && in_focus_scope(object, state) &&
      (!is_scroll_region(object) || scroll_region_overflows(object));
}

static lv_obj_t *first_focus_candidate(const app_input_state_t *state) {
  if (!state || !state->group) return nullptr;
  for (uint32_t index = 0; index < lv_group_get_obj_count(state->group); ++index) {
    lv_obj_t *object = lv_group_get_obj_by_index(state->group, index);
    if (focus_candidate(object, state) && !is_software_keyboard(object))
      return object;
  }
  return nullptr;
}

static void refresh_focus(app_input_state_t *state) {
  state->scope = find_focus_scope(lv_layer_top());
  if (!state->scope) state->scope = find_focus_scope(lv_screen_active());
  // Removing a focused disabled/hidden object makes LVGL refocus using its
  // PREV policy, which can wrap around to a bottom navigation item. Choose a
  // visible fallback before pruning the group so that cleanup preserves order.
  if (!focus_candidate(lv_group_get_focused(state->group), state)) {
    if (lv_obj_t *fallback = first_focus_candidate(state))
      lv_group_focus_obj(fallback);
  }
  collect_focusable(lv_screen_active(), state->group, state);
  collect_focusable(lv_layer_top(), state->group, state);
  if (!focus_candidate(lv_group_get_focused(state->group), state)) {
    if (lv_obj_t *fallback = first_focus_candidate(state))
      lv_group_focus_obj(fallback);
  }
}

static bool has_click_action(lv_obj_t *object) {
  if (!lv_obj_has_flag(object, LV_OBJ_FLAG_CLICKABLE)) return false;
  for (uint32_t i = 0; i < lv_obj_get_event_count(object); ++i) {
    const auto code = lv_obj_get_event_dsc(object, i)->filter;
    if (code == LV_EVENT_CLICKED || code == LV_EVENT_SHORT_CLICKED)
      return true;
  }
  return false;
}

static bool has_application_focus_outline(lv_obj_t *object) {
  const lv_style_selector_t selectors[] = {LV_STATE_FOCUS_KEY, LV_STATE_FOCUSED};
  for (const auto selector : selectors) {
    lv_style_value_t width;
    if (lv_obj_get_local_style_prop(object, LV_STYLE_OUTLINE_WIDTH, &width,
                                    selector) == LV_STYLE_RES_FOUND &&
        width.num > 0)
      return true;
  }
  return false;
}

static bool is_switch(lv_obj_t *object) {
  return object && lv_obj_has_class(object, &lv_switch_class);
}

/* Draw after the children, inside the widget's bounds. An external outline is
 * clipped by zero-padding lists and edge-to-edge photo grids; a normal border
 * changes layout and can be covered by a canvas/image child. */
static void draw_keyboard_focus(lv_event_t *event) {
  auto *state = static_cast<app_input_state_t *>(lv_event_get_user_data(event));
  lv_obj_t *object = lv_event_get_target_obj(event);
  if (!state->keyboard || !state->focus_visible ||
      lv_group_get_focused(state->group) != object ||
      !lv_obj_has_state(object, LV_STATE_FOCUSED) ||
      object_disabled_in_tree(object) || has_application_focus_outline(object))
    return;
  lv_area_t area;
  lv_obj_get_coords(object, &area);
  lv_draw_rect_dsc_t ring;
  lv_draw_rect_dsc_init(&ring);
  ring.bg_opa = LV_OPA_TRANSP;
  ring.border_opa = LV_OPA_COVER;
  ring.border_side = LV_BORDER_SIDE_FULL;
  ring.border_width = 3;
  // Use a neutral ring for every control so keyboard focus stays distinct
  // from blue action fills, selected states, and switch indicators.
  ring.border_color = lv_color_hex(0x252932);
  ring.radius = lv_obj_get_style_radius(object, LV_PART_MAIN);
  lv_draw_rect(lv_event_get_layer(event), &ring, &area);
  // A white inner edge keeps the same inset ring visible over dark content.
  if (lv_area_get_width(&area) > 4 && lv_area_get_height(&area) > 4) {
    lv_area_increase(&area, -2, -2);
    ring.border_width = 1;
    ring.border_color = lv_color_white();
    ring.radius = LV_MAX(0, ring.radius - 2);
    lv_draw_rect(lv_event_get_layer(event), &ring, &area);
  }
}

static bool contains_object(lv_obj_t *ancestor, lv_obj_t *object) {
  for (; object; object = lv_obj_get_parent(object))
    if (object == ancestor) return true;
  return false;
}

static bool intersect_bounds(lv_area_t *area, const lv_area_t &clip) {
  area->x1 = LV_MAX(area->x1, clip.x1);
  area->y1 = LV_MAX(area->y1, clip.y1);
  area->x2 = LV_MIN(area->x2, clip.x2);
  area->y2 = LV_MIN(area->y2, clip.y2);
  return area->x1 <= area->x2 && area->y1 <= area->y2;
}

static bool visible_navigation_bounds(lv_obj_t *object, lv_area_t *area) {
  lv_obj_get_coords(object, area);
  lv_display_t *display = lv_obj_get_display(object);
  const lv_area_t screen{0, 0, lv_display_get_horizontal_resolution(display) - 1,
                         lv_display_get_vertical_resolution(display) - 1};
  if (!intersect_bounds(area, screen)) return false;
  for (auto *parent = lv_obj_get_parent(object); parent;
       parent = lv_obj_get_parent(parent)) {
    if (lv_obj_has_flag(parent, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) continue;
    lv_area_t clip;
    lv_obj_get_coords(parent, &clip);
    if (!intersect_bounds(area, clip)) return false;
  }
  return true;
}

static bool horizontal_key(uint32_t key) {
  return key == LV_KEY_LEFT || key == LV_KEY_RIGHT;
}

static bool previous_key(uint32_t key) {
  return key == LV_KEY_LEFT || key == LV_KEY_UP;
}

static bool region_can_scroll(lv_obj_t *region, uint32_t key) {
  if (!scroll_region_overflows(region)) return false;
  const lv_dir_t direction = lv_obj_get_scroll_dir(region);
  if (horizontal_key(key)) {
    return (direction & LV_DIR_HOR) &&
        (key == LV_KEY_LEFT ? lv_obj_get_scroll_left(region)
                            : lv_obj_get_scroll_right(region)) > 0;
  }
  return (direction & LV_DIR_VER) &&
      (key == LV_KEY_UP ? lv_obj_get_scroll_top(region)
                        : lv_obj_get_scroll_bottom(region)) > 0;
}

struct navigation_target {
  lv_obj_t *object = nullptr;
  lv_area_t area{};
  int64_t score = INT64_MAX;
};

static navigation_target directional_target(lv_obj_t *object,
    const lv_area_t &origin, uint32_t key, app_input_state_t *state,
    lv_obj_t *within = nullptr) {
  navigation_target best;
  const bool horizontal = horizontal_key(key);
  const bool previous = previous_key(key);
  const bool browsing = in_scroll_region(object);
  const int32_t x = (origin.x1 + origin.x2) / 2;
  const int32_t y = (origin.y1 + origin.y2) / 2;
  for (uint32_t i = 0; i < lv_group_get_obj_count(state->group); ++i) {
    auto *candidate = lv_group_get_obj_by_index(state->group, i);
    if (candidate == object || !focus_candidate(candidate, state) ||
        contains_object(candidate, object) ||
        (within && !contains_object(within, candidate)))
      continue;
    lv_area_t area, full;
    lv_obj_get_coords(candidate, &full);
    area = full;
    if (browsing || in_scroll_region(candidate)) {
      if (!visible_navigation_bounds(candidate, &area)) continue;
      // Explicit browsing regions reveal clipped controls by scrolling first.
      if (!is_scroll_region(candidate) &&
          (area.x1 != full.x1 || area.y1 != full.y1 ||
           area.x2 != full.x2 || area.y2 != full.y2))
        continue;
    }
    int32_t cx = (area.x1 + area.x2) / 2;
    int32_t cy = (area.y1 + area.y2) / 2;
    // Treat a content region as an entrance at its near edge. Using its center
    // would favor a distant button over the intervening read-only content.
    if (is_scroll_region(candidate)) {
      if (horizontal) {
        cx = previous ? area.x2 : area.x1;
        cy = LV_CLAMP(area.y1, y, area.y2);
      } else {
        cy = previous ? area.y2 : area.y1;
        cx = LV_CLAMP(area.x1, x, area.x2);
      }
    }
    const int32_t dx = cx - x;
    const int32_t dy = cy - y;
    const int32_t delta = horizontal ? dx : dy;
    if (previous ? delta >= 0 : delta <= 0) continue;
    const bool same_band = horizontal
        ? origin.y1 <= area.y2 && area.y1 <= origin.y2
        : origin.x1 <= area.x2 && area.x1 <= origin.x2;
    const int64_t primary = abs(delta);
    const int64_t secondary = abs(horizontal ? dy : dx);
    const int64_t score = (same_band ? 0 : INT64_C(1) << 50) +
                          primary * primary + secondary * secondary;
    if (score < best.score) best = {candidate, area, score};
  }
  return best;
}

static void navigation_focus(lv_obj_t *object, app_input_state_t *state) {
  state->navigation_region = nullptr;
  // Explicit browsing regions select visible candidates and scroll in steps.
  // Other lists retain LVGL's existing reveal-on-focus navigation behavior.
  const bool browsing = in_scroll_region(object);
  const bool reveal = browsing &&
      lv_obj_has_flag(object, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
  if (reveal) lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
  lv_group_focus_obj(object);
  if (reveal && lv_obj_is_valid(object))
    lv_obj_add_flag(object, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
  if (!browsing && lv_obj_is_valid(object))
    lv_obj_scroll_to_view_recursive(object, LV_ANIM_OFF);
}

static void navigate_keyboard_focus(lv_event_t *event) {
  auto *state = static_cast<app_input_state_t *>(lv_event_get_user_data(event));
  lv_obj_t *object = lv_event_get_target_obj(event);
  const uint32_t key = lv_event_get_key(event);
  if (lv_group_get_focused(state->group) != object ||
      object_disabled_in_tree(object))
    return;
  if (is_switch(object) && key == ' ') {
    lv_event_stop_processing(event);
    // Space arrives as a repeating character key, unlike Enter's native
    // press/release activation. Change the value only once per physical press.
    if (state->space_pressed) return;
    state->space_pressed = true;
    lv_obj_set_state(object, LV_STATE_CHECKED,
                     !lv_obj_has_state(object, LV_STATE_CHECKED));
    lv_obj_send_event(object, LV_EVENT_VALUE_CHANGED, nullptr);
    return;
  }
  if ((!horizontal_key(key) && key != LV_KEY_UP && key != LV_KEY_DOWN) ||
      lv_obj_is_editable(object) ||
      (horizontal_key(key) && lv_obj_has_flag(object, LV_OBJ_FLAG_CHECKABLE) &&
       !is_switch(object)))
    return;
  // Preprocess arrows before LVGL's base object handler. Otherwise a region
  // would scroll once natively and then move focus or scroll a second time.
  lv_event_stop_processing(event);
  lv_obj_update_layout(object);
  lv_area_t origin;
  if (in_scroll_region(object)) {
    if (!visible_navigation_bounds(object, &origin)) return;
  } else {
    lv_obj_get_coords(object, &origin);
  }
  if (is_scroll_region(object)) {
    if (state->navigation_region == object) {
      origin = state->navigation_origin;
    } else if (horizontal_key(key)) {
      origin.x1 = origin.x2 = previous_key(key) ? origin.x2 + 1 : origin.x1 - 1;
    } else {
      origin.y1 = origin.y2 = previous_key(key) ? origin.y2 + 1 : origin.y1 - 1;
    }
  }

  for (auto *region = object; region; region = lv_obj_get_parent(region)) {
    if (!region_can_scroll(region, key) || !in_focus_scope(region, state)) continue;
    lv_area_t viewport;
    if (!visible_navigation_bounds(region, &viewport)) continue;
    auto target = directional_target(object, origin, key, state, region);
    const int32_t extent = horizontal_key(key) ? lv_area_get_width(&viewport)
                                              : lv_area_get_height(&viewport);
    const int32_t step = LV_MAX(1, extent / 4);
    const int32_t gap = !target.object ? INT32_MAX : horizontal_key(key)
        ? (previous_key(key) ? origin.x1 - target.area.x2
                             : target.area.x1 - origin.x2)
        : (previous_key(key) ? origin.y1 - target.area.y2
                             : target.area.y1 - origin.y2);
    if (target.object && gap <= step) {
      navigation_focus(target.object, state);
      return;
    }
    const int32_t old_x = lv_obj_get_scroll_x(region);
    const int32_t old_y = lv_obj_get_scroll_y(region);
    const int32_t offset = previous_key(key) ? -step : step;
    if (horizontal_key(key))
      lv_obj_scroll_to_x(region, old_x + offset, LV_ANIM_OFF);
    else
      lv_obj_scroll_to_y(region, old_y + offset, LV_ANIM_OFF);
    const int32_t dx = lv_obj_get_scroll_x(region) - old_x;
    const int32_t dy = lv_obj_get_scroll_y(region) - old_y;
    if (!dx && !dy) continue;
    navigation_focus(region, state);
    state->navigation_region = region;
    // Retain the reading position when control focus becomes viewport focus.
    // Clamp at its edge as the old control scrolls out of sight.
    origin.x1 = LV_CLAMP(viewport.x1, origin.x1 - dx, viewport.x2);
    origin.x2 = LV_CLAMP(viewport.x1, origin.x2 - dx, viewport.x2);
    origin.y1 = LV_CLAMP(viewport.y1, origin.y1 - dy, viewport.y2);
    origin.y2 = LV_CLAMP(viewport.y1, origin.y2 - dy, viewport.y2);
    state->navigation_origin = origin;
    return;
  }
  // Scroll limits and unused axes lead naturally to the next visible control.
  if (auto target = directional_target(object, origin, key, state); target.object)
    navigation_focus(target.object, state);
}

static void reset_navigation_origin(lv_event_t *event) {
  auto *state = static_cast<app_input_state_t *>(lv_event_get_user_data(event));
  state->navigation_region = nullptr;
}

static void watch_navigation_object(lv_obj_t *object, app_input_state_t *state) {
  bool custom_keys = false;
  for (uint32_t i = 0; i < lv_obj_get_event_count(object); ++i) {
    lv_event_dsc_t *descriptor = lv_obj_get_event_dsc(object, i);
    if (lv_event_dsc_get_cb(descriptor) == draw_keyboard_focus) return;
    if ((descriptor->filter & ~LV_EVENT_PREPROCESS) == LV_EVENT_KEY) custom_keys = true;
  }
  lv_obj_add_event_cb(object, draw_keyboard_focus, LV_EVENT_DRAW_POST, state);
  // Reveal a nested viewport by scrolling its ancestors, preserving its own
  // content position just as LVGL does for other focused objects.
  lv_obj_add_flag(object, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
  lv_obj_add_event_cb(object, reset_navigation_origin, LV_EVENT_FOCUSED, state);
  if (!custom_keys)
    lv_obj_add_event_cb(object, navigate_keyboard_focus,
        static_cast<lv_event_code_t>(LV_EVENT_KEY | LV_EVENT_PREPROCESS), state);
  if (has_application_focus_outline(object)) return;
  // Replace the theme's clipped exterior outline without changing dimensions.
  lv_obj_set_style_outline_opa(object, LV_OPA_TRANSP, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_opa(object, LV_OPA_TRANSP, LV_STATE_FOCUSED);
}

static void focus_object_event(lv_event_t *event) {
  auto *state = static_cast<app_input_state_t *>(lv_event_get_user_data(event));
  lv_obj_t *object = lv_event_get_target_obj(event);
  if (!state || !state->group || !object || !lv_obj_is_editable(object) ||
      is_software_keyboard(object) || object_hidden_in_tree(object) ||
      object_disabled_in_tree(object) || !in_focus_scope(object, state))
    return;

  state->focus_suppressed = false;
  if (lv_obj_get_group(object) != state->group) {
    lv_group_add_obj(state->group, object);
  } else if (lv_group_get_focused(state->group) != object) {
    lv_group_focus_obj(object);
  }
  if (state->hardware_keyboard) {
    hide_software_keyboards(lv_screen_active(), state->group);
    hide_software_keyboards(lv_layer_bottom(), state->group);
    hide_software_keyboards(lv_layer_top(), state->group);
    hide_software_keyboards(lv_layer_sys(), state->group);
  }
}

extern "C" bool cm0_input_toggle_language(lv_obj_t *textarea) {
  if (!textarea || lv_group_get_focused(lv_group_get_default()) != textarea ||
      !lv_obj_has_class(textarea, &lv_textarea_class)) return false;
  bool handled = false;
  lv_obj_send_event(textarea, LV_EVENT_LILYGO_INPUT_METHOD_TOGGLE, &handled);
  return handled;
}

static void toggle_language_event(lv_event_t *event) {
  auto *state = static_cast<app_input_state_t *>(lv_event_get_user_data(event));
  auto *handled = static_cast<bool *>(lv_event_get_param(event));
  if (!handled || !state->group || state->focus_suppressed ||
      (state->keyboard && lv_indev_get_group(state->keyboard) != state->group)) return;
  lv_obj_t *editor = lv_group_get_focused(state->group);
  auto *target = lv_event_get_target(event);
  if (!editor || (target != state->keyboard && target != editor) ||
      !lv_obj_has_class(editor, &lv_textarea_class) || !in_focus_scope(editor, state)) return;
  *handled = state->ime.toggle(editor, keyboard_for(editor));
}

static void watch_editable_object(lv_obj_t *object, app_input_state_t *state) {
  if (!object || !state || !lv_obj_is_editable(object)) return;
  const uint32_t event_count = lv_obj_get_event_count(object);
  for (uint32_t index = 0; index < event_count; ++index) {
    lv_event_dsc_t *descriptor = lv_obj_get_event_dsc(object, index);
    if (descriptor && lv_event_dsc_get_cb(descriptor) == focus_object_event &&
        lv_event_dsc_get_user_data(descriptor) == state)
      return;
  }
  lv_obj_add_event_cb(object, focus_object_event, LV_EVENT_FOCUSED, state);
  if (lv_obj_has_class(object, &lv_textarea_class))
    lv_obj_add_event_cb(object, toggle_language_event, LV_EVENT_LILYGO_INPUT_METHOD_TOGGLE, state);
}

static void hardware_key_event(lv_event_t *event) {
  auto *state = static_cast<app_input_state_t *>(lv_event_get_user_data(event));
  if (!state || !state->keyboard || !state->running || !state->group)
    return;
  // Games may temporarily detach the keypad or give it a private group.
  if (lv_indev_get_group(state->keyboard) != state->group) return;

  const uint32_t key = lv_indev_get_key(state->keyboard);
  const lv_indev_state_t input_state = lv_indev_get_state(state->keyboard);
  if (input_state == LV_INDEV_STATE_RELEASED) {
    if (key == LV_KEY_ESC) state->esc_pressed = false;
    if (key == LV_KEY_ENTER) state->enter_pressed = false;
    if (key == ' ') state->space_pressed = false;
    return;
  }
  if (input_state != LV_INDEV_STATE_PRESSED) return;
  if (!state->focus_visible) {
    state->focus_visible = true;
    if (lv_obj_t *focused = lv_group_get_focused(state->group))
      lv_obj_invalidate(focused);
  }
  if (!state->focus_suppressed) refresh_focus(state);

  auto *editor = lv_group_get_focused(state->group);
  if (editor && lv_obj_has_class(editor, &lv_textarea_class) &&
      state->ime.key(editor, key, keyboard_for(editor))) {
    // One physical press must not both confirm a candidate and submit a form.
    lv_indev_wait_release(state->keyboard);
    return;
  }

  /* LVGL emits LV_EVENT_KEY repeatedly while a key is held. ESC changes the
   * group itself, so processing its repeat would immediately quit the app
   * after the first press had already left the focused field. */
  if (key == LV_KEY_ESC) {
    if (state->esc_pressed) return;
    state->esc_pressed = true;
  }
  /* The indev callback runs on every pressed sample, including polls before
   * LVGL's long-press threshold. Submit through the software keyboard once
   * per physical Enter press. */
  if (key == LV_KEY_ENTER) {
    if (state->enter_pressed) return;
    state->enter_pressed = true;
  }

  if (state->focus_suppressed &&
      (key == LV_KEY_LEFT || key == LV_KEY_RIGHT || key == LV_KEY_UP ||
       key == LV_KEY_DOWN || key == LV_KEY_ENTER || key == LV_KEY_NEXT ||
       key == LV_KEY_PREV)) {
    state->focus_suppressed = false;
    refresh_focus(state);
  }
  if (key == LV_KEY_ENTER) {
    lv_obj_t *focused = lv_group_get_focused(state->group);
    if (focused && lv_obj_is_editable(focused) &&
        notify_software_keyboard(focused, LV_EVENT_READY)) {
      /* A software keyboard sends READY to both itself and its textarea. The
       * hardware path already sent READY to the keyboard above, so remove the
       * textarea briefly to avoid submitting twice when LVGL continues its
       * normal keypad routing. Restore focus for the next character. */
      if (lv_obj_is_valid(focused) &&
          lv_obj_get_group(focused) == state->group)
        lv_group_remove_obj(focused);
      if (lv_obj_is_valid(focused) && !object_hidden_in_tree(focused)) {
        lv_group_add_obj(state->group, focused);
        lv_group_focus_obj(focused);
      }
      lv_indev_stop_processing(state->keyboard);
    }
    return;
  }
  if (key != LV_KEY_ESC) return;

  lv_obj_t *focused = state->group ? lv_group_get_focused(state->group) : nullptr;
  if (focused && !object_hidden_in_tree(focused) &&
      (lv_obj_is_editable(focused) || is_software_keyboard(focused))) {
    /* Existing apps attach their cleanup callbacks to the LVGL keyboard
     * rather than to the textarea.  A hardware Esc has no keyboard button to
     * generate LV_EVENT_CANCEL, so mirror that part of LVGL's software
     * keyboard contract before dropping focus. */
    notify_software_keyboard(lv_obj_is_editable(focused)
                                 ? focused
                                 : lv_keyboard_get_textarea(focused),
                             LV_EVENT_CANCEL);
    /* Removing the whole focus set deliberately leaves the application with
     * no focused input. Focus collection stays suspended until the next touch
     * so the user can choose a new field. */
    lv_group_remove_all_objs(state->group);
    state->focus_suppressed = true;
    state->focus_visible = false;
  } else {
    /* LVGL's keypad path forwards LV_EVENT_KEY to the focused object after
     * the indev callback. Clear the group first so an application's focused
     * button cannot observe an Esc that belongs to the runtime exit action. */
    lv_group_remove_all_objs(state->group);
    *state->running = 0;
  }
  lv_indev_stop_processing(state->keyboard);
}

static void keyboard_deleted(lv_event_t *event) {
  auto *state = static_cast<app_input_state_t *>(lv_event_get_user_data(event));
  if (!state || lv_event_get_target(event) != state->keyboard) return;
  // The runtime deletes its group before lv_deinit() deletes input devices.
  // LVGL clears that indev association, while state->group may already be stale.
  if (lv_group_t *group = lv_indev_get_group(state->keyboard)) {
    if (lv_obj_t *focused = lv_group_get_focused(group)) lv_obj_invalidate(focused);
  }
  /* evdev deletes the old indev when a driver rebind removes its event node.
   * Never retain that pointer or a held Enter/Esc across a reconnect. */
  state->ime.blur();
  state->keyboard = nullptr;
  state->navigation_region = nullptr;
  state->hardware_keyboard = false;
  state->focus_visible = false;
  state->esc_pressed = false;
  state->enter_pressed = false;
  state->space_pressed = false;
  state->keyboard_scan_at = lv_tick_get();
}

static void attach_keyboard(app_input_state_t *state, lv_indev_t *keyboard,
                             bool hardware_keyboard) {
  state->keyboard = keyboard;
  state->navigation_region = nullptr;
  state->hardware_keyboard = keyboard && hardware_keyboard;
  state->focus_visible = false;
  state->esc_pressed = false;
  state->enter_pressed = false;
  state->space_pressed = false;
  if (!keyboard) return;
  state->focus_suppressed = false;
  lv_indev_set_group(keyboard, state->group);
  lv_indev_add_event_cb(keyboard, hardware_key_event, LV_EVENT_KEY, state);
  lv_indev_add_event_cb(keyboard, toggle_language_event, LV_EVENT_LILYGO_INPUT_METHOD_TOGGLE, state);
  lv_indev_add_event_cb(keyboard, keyboard_deleted, LV_EVENT_DELETE, state);
  if (lv_obj_t *focused = lv_group_get_focused(state->group))
    lv_obj_invalidate(focused);
}

static void pointer_focus_event(lv_event_t *event) {
  auto *state = static_cast<app_input_state_t *>(lv_event_get_user_data(event));
  if (!state || !state->group) return;
  state->navigation_region = nullptr;
  state->focus_visible = true;
  state->focus_suppressed = false;
  /* ESC deliberately removes all group members.  Re-add the object under the
   * pointer before LVGL performs its normal click-to-focus step, otherwise a
   * textarea cannot be focused again after leaving it with ESC. */
  lv_obj_t *active = lv_indev_get_active_obj();
  // The candidate bar is an accessory of the editor, not a focus target.
  auto *panel = state->ime.panel();
  for (auto *part = active; part; part = lv_obj_get_parent(part))
    if (part == panel) return;
  if (active && lv_obj_is_editable(active) && !object_hidden_in_tree(active) &&
      !lv_obj_has_state(active, LV_STATE_DISABLED) &&
      lv_obj_get_group(active) != state->group)
    lv_group_add_obj(state->group, active);
  refresh_focus(state);
}

static void collect_focusable(lv_obj_t *object, lv_group_t *group,
                              app_input_state_t *state) {
  if (!object || !group || object == state->ime.panel()) return;
  if (is_software_keyboard(object)) state->ime.watch_keyboard(object);
  if (!in_focus_scope(object, state) && lv_obj_get_group(object) == group)
    lv_group_remove_obj(object);
  if (object_hidden_in_tree(object) || object_disabled_in_tree(object)) {
    if (lv_obj_get_group(object) == group) lv_group_remove_obj(object);
    const uint32_t hidden_children = lv_obj_get_child_count(object);
    for (uint32_t index = 0; index < hidden_children; ++index)
      collect_focusable(lv_obj_get_child(object, static_cast<int32_t>(index)),
                        group, state);
    return;
  }
  watch_editable_object(object, state);
  const bool editable = lv_obj_is_editable(object);
  const bool user_focused = lv_obj_has_state(object, LV_STATE_FOCUSED);
  /* Standard widgets, including textareas, participate immediately. Custom
   * editable objects can opt in by taking focus; clickable cards participate
   * when they have an activation callback rather than merely container flags. */
  const bool navigable = in_focus_scope(object, state) &&
      !is_focus_scope(object) && !is_software_keyboard(object) &&
      ((is_scroll_region(object) && scroll_region_overflows(object)) ||
       (lv_obj_has_flag(object, LV_OBJ_FLAG_CLICKABLE) &&
        (lv_obj_is_group_def(object) || (editable && user_focused) ||
         has_click_action(object))));
  if (navigable) {
    watch_navigation_object(object, state);
    if (lv_obj_get_group(object) == nullptr) {
      if (is_scroll_region(object))
        add_scroll_region(object, group);
      else
        lv_group_add_obj(group, object);
    }
  } else if (is_scroll_region(object) && lv_obj_get_group(object) == group) {
    lv_group_remove_obj(object);
  } else if (!lv_obj_has_flag(object, LV_OBJ_FLAG_CLICKABLE) &&
             lv_obj_is_group_def(object) && lv_obj_get_group(object) == group) {
    lv_group_remove_obj(object);
  }
  const uint32_t children = lv_obj_get_child_count(object);
  for (uint32_t index = 0; index < children; ++index)
    collect_focusable(lv_obj_get_child(object, static_cast<int32_t>(index)),
                      group, state);
}

static void input_housekeeping(lv_timer_t *timer) {
  auto *state = static_cast<app_input_state_t *>(lv_timer_get_user_data(timer));
  if (!state || !state->group) return;
  if (!state->keyboard &&
      lv_tick_elaps(state->keyboard_scan_at) >= kKeyboardScanInterval) {
    state->keyboard_scan_at = lv_tick_get();
    bool present = false;
    lv_indev_t *keyboard = cm0_input_create_keyboard(&present);
    attach_keyboard(state, keyboard, present);
  }
  if (!state->focus_suppressed) {
    refresh_focus(state);
  }
  auto *editor = lv_group_get_focused(state->group);
  const bool private_group = state->keyboard && lv_indev_get_group(state->keyboard) != state->group;
  if (!private_group && !state->focus_suppressed && editor &&
      lv_obj_has_class(editor, &lv_textarea_class) && in_focus_scope(editor, state)) {
    state->ime.focus(editor, keyboard_for(editor));
    state->ime.maintain();
  } else {
    state->ime.blur();
  }
  if (!state->hardware_keyboard) return;

  /* Existing applications still create LVGL's software keyboard. Keep it
   * hidden whenever the TCA8418 is available, including after a view creates
   * a new keyboard or explicitly asks it to show. */
  hide_software_keyboards(lv_screen_active(), state->group);
  hide_software_keyboards(lv_layer_bottom(), state->group);
  hide_software_keyboards(lv_layer_top(), state->group);
  hide_software_keyboards(lv_layer_sys(), state->group);
}

static int32_t clamp_dimension(int32_t value, int32_t minimum,
                               int32_t maximum) {
  if (value < minimum)
    return minimum;
  if (value > maximum)
    return maximum;
  return value;
}

static void exit_gesture_input_event(lv_event_t *event) {
  auto *gesture =
      static_cast<app_exit_gesture_t *>(lv_event_get_user_data(event));
  if (!gesture || !gesture->input)
    return;

  switch (lv_event_get_code(event)) {
  case LV_EVENT_PRESSED: {
    lv_indev_get_point(gesture->input, &gesture->start);
    gesture->tracking = gesture->start.y >= gesture->minimum_start_y;
    break;
  }
  case LV_EVENT_RELEASED:
    gesture->tracking = false;
    break;
  case LV_EVENT_DELETE:
    gesture->input = NULL;
    gesture->tracking = false;
    break;
  default:
    break;
  }
}

static void exit_gesture_timer_tick(lv_timer_t *timer) {
  auto *gesture =
      static_cast<app_exit_gesture_t *>(lv_timer_get_user_data(timer));
  if (!gesture || !gesture->tracking || !gesture->input ||
      lv_indev_get_state(gesture->input) != LV_INDEV_STATE_PRESSED)
    return;

  lv_point_t current;
  lv_indev_get_point(gesture->input, &current);
  const int32_t upward = gesture->start.y - current.y;
  const int32_t horizontal = current.x >= gesture->start.x
                                 ? current.x - gesture->start.x
                                 : gesture->start.x - current.x;
  if (upward >= gesture->required_distance && upward > horizontal) {
    gesture->tracking = false;
    app_running = 0;
  }
}

static void display_deleted(lv_event_t *event) {
  (void)event;
  app_running = 0;
  display_alive = 0;
}

class AppDisplayRuntime {
public:
  AppDisplayRuntime() {
    lv_init();
    lv_tick_set_cb(tick_ms);
    lv_log_register_print_cb(lvgl_log);
  }

  ~AppDisplayRuntime() {
    if (display_ && display_alive)
      lv_display_delete(display_);
#if defined(CM0_APP_SIMULATOR)
    if (display_)
      lv_sdl_quit();
#endif
    lv_log_register_print_cb(NULL);
    lilygo_ui_fonts_deinit();
    lv_deinit();
  }

  void set_display(lv_display_t *display) { display_ = display; }

private:
  lv_display_t *display_ = nullptr;
};

class AppSession {
public:
  explicit AppSession(const cm0_app_descriptor_t &descriptor)
      : descriptor_(descriptor) {}

  ~AppSession() {
    if (opened_ && descriptor_.close)
      descriptor_.close();
  }

  void open(const cm0_app_context_t &context) {
    descriptor_.open(&context);
    opened_ = true;
  }

private:
  const cm0_app_descriptor_t &descriptor_;
  bool opened_ = false;
};

#if defined(CM0_APP_SIMULATOR)
static void fit_simulator_window(lv_display_t *display, int width, int height) {
  SDL_Window *window = lv_sdl_window_get_window(display);
  int display_index = window ? SDL_GetWindowDisplayIndex(window) : -1;
  SDL_Rect usable_bounds;
  if (display_index < 0 ||
      SDL_GetDisplayUsableBounds(display_index, &usable_bounds) != 0)
    return;

  const float usable_fraction = 0.90f;
  float horizontal_zoom = usable_bounds.w * usable_fraction / (float)width;
  float vertical_zoom = usable_bounds.h * usable_fraction / (float)height;
  float zoom =
      horizontal_zoom < vertical_zoom ? horizontal_zoom : vertical_zoom;
  if (zoom >= 1.0f)
    return;

  lv_sdl_window_set_zoom(display, zoom);
  lv_display_set_resolution(display, width, height);
  SDL_SetWindowPosition(
      window, usable_bounds.x + (usable_bounds.w - (int)(width * zoom)) / 2,
      usable_bounds.y + (usable_bounds.h - (int)(height * zoom)) / 2);
}
#endif

static int parse_options(int argc, char **argv,
                         app_runtime_options_t *options) {
  options->display_backend = LILYGO_UI_DEFAULT_DISPLAY_BACKEND;
  options->fbdev_path = LILYGO_UI_DEFAULT_FBDEV_PATH;
  options->drm_path = LILYGO_UI_DEFAULT_DRM_PATH;
  options->drm_connector_id = -1;
  options->input_path = LILYGO_UI_DEFAULT_INPUT_PATH;
  options->orientation = LILYGO_UI_DEFAULT_ORIENTATION;
  options->width = LILYGO_UI_DEFAULT_WIDTH;
  options->height = LILYGO_UI_DEFAULT_HEIGHT;

  for (int i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "--app-id") == 0 && i + 1 < argc)
      options->app_id = argv[++i];
    else if (strcmp(argv[i], "--app-name") == 0 && i + 1 < argc)
      ++i;
    else if (strcmp(argv[i], "--display") == 0 && i + 1 < argc)
      options->display_backend = argv[++i];
    else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc)
      options->width = atoi(argv[++i]);
    else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc)
      options->height = atoi(argv[++i]);
    else if (strcmp(argv[i], "--fbdev") == 0 && i + 1 < argc)
      options->fbdev_path = argv[++i];
    else if (strcmp(argv[i], "--drm") == 0 && i + 1 < argc)
      options->drm_path = argv[++i];
    else if (strcmp(argv[i], "--drm-connector") == 0 && i + 1 < argc)
      options->drm_connector_id = strtoll(argv[++i], NULL, 10);
    else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc)
      options->input_path = argv[++i];
    else if (strcmp(argv[i], "--orientation") == 0 && i + 1 < argc)
      options->orientation = argv[++i];
    else
      return -1;
  }
  const bool valid_orientation =
      strcmp(options->orientation, "portrait") == 0 ||
      strcmp(options->orientation, "landscape") == 0;
  return options->width >= 320 && options->height >= 240 && valid_orientation
             ? 0
             : -1;
}

static void apply_display_orientation(lv_display_t *display,
                                      const app_runtime_options_t *options) {
  const bool landscape = strcmp(options->orientation, "landscape") == 0;
#if defined(CM0_APP_SIMULATOR)
  lv_display_set_resolution(display,
                            landscape ? options->height : options->width,
                            landscape ? options->width : options->height);
#else
  const bool native_landscape = lv_display_get_original_horizontal_resolution(display) >
                                lv_display_get_original_vertical_resolution(display);
  const auto rotation = landscape != native_landscape ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0;
  // Setting the same rotation still sends a resolution event in LVGL, which
  // needlessly rebuilds the DRM/EGL display during portrait startup.
  if (lv_display_get_rotation(display) != rotation)
    lv_display_set_rotation(display, rotation);
#endif
}

static lv_obj_t *create_app_root(void) {
  lv_obj_t *screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_hex(kPageBackgroundColor), 0);
  lv_obj_set_style_bg_grad_dir(screen, LV_GRAD_DIR_NONE, 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(screen, 36, 0);
  lv_obj_set_style_clip_corner(screen, true, 0);

  lv_obj_t *system_layer = lv_layer_top();
  lv_obj_t *status = cm0_status_bar_create(system_layer);
  if (!status)
    return nullptr;
  lv_obj_align(status, LV_ALIGN_TOP_MID, 0, 0);

  lv_obj_t *content = lv_obj_create(screen);
  lv_obj_set_size(content, LV_PCT(100), LV_PCT(100));
  lv_obj_align(content, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_set_style_pad_top(content, CM0_STATUS_BAR_HEIGHT, 0);
  lv_obj_set_style_border_width(content, 0, 0);
  lv_obj_set_style_radius(content, 0, 0);
  lv_obj_set_style_bg_color(content, lv_color_hex(kPageBackgroundColor), 0);
  lv_obj_set_style_bg_grad_dir(content, LV_GRAD_DIR_NONE, 0);
  lv_obj_set_style_bg_opa(content, LV_OPA_COVER, 0);
  lv_obj_clear_flag(content, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *home_indicator = cm0_home_indicator_create(system_layer);
  if (!home_indicator)
    return nullptr;
  lv_obj_set_size(home_indicator, LV_PCT(100), 38);
  lv_obj_align(home_indicator, LV_ALIGN_BOTTOM_MID, 0, -3);
  lv_obj_clear_flag(home_indicator,
                    static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE |
                                               LV_OBJ_FLAG_CLICKABLE));
  return content;
}

static lv_display_t *create_display(const app_runtime_options_t *options,
                                    lv_indev_t **input, lv_indev_t **keyboard,
                                    bool *keyboard_present) {
  *input = NULL;
  *keyboard = NULL;
  *keyboard_present = false;
#if defined(CM0_APP_SIMULATOR)
  if (strcmp(options->display_backend, "sdl") != 0)
    return NULL;
  SDL_SetHint(SDL_HINT_VIDEO_HIGHDPI_DISABLED, "0");
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
  lv_display_t *display = lv_sdl_window_create(options->width, options->height);
  if (display) {
    lv_sdl_window_set_title(display,
                            options->app_id ? options->app_id : "LILYGO UI App");
    lv_sdl_window_set_resizeable(display, true);
    fit_simulator_window(display, options->width, options->height);
    *input = cm0_input_create_pointer(options->input_path);
    *keyboard = cm0_input_create_keyboard(keyboard_present);
  }
  return display;
#else
  lv_display_t *display = NULL;
  lv_result_t result = LV_RESULT_INVALID;
  if (strcmp(options->display_backend, "fbdev") == 0) {
#if LV_USE_LINUX_FBDEV
    display = lv_linux_fbdev_create();
    if (display)
      result = lv_linux_fbdev_set_file(display, options->fbdev_path);
#endif
  } else if (strcmp(options->display_backend, "drm") == 0) {
#if LV_USE_LINUX_DRM
    display = lv_linux_drm_create();
    if (display)
      result = lv_linux_drm_set_file(display, options->drm_path,
                                     options->drm_connector_id);
#endif
  }
  if (display && result != LV_RESULT_OK) {
    lv_display_delete(display);
    display = NULL;
  }
  if (display) {
    *input = cm0_input_create_pointer(options->input_path);
    *keyboard = cm0_input_create_keyboard(keyboard_present);
  }
  return display;
#endif
}

int cm0_app_run(int argc, char **argv, const cm0_app_descriptor_t *descriptor) {
  const uint32_t startup_started = tick_ms();
  app_runtime_options_t options{};
  if (parse_options(argc, argv, &options) != 0) {
    fprintf(stderr, "cm0-app: invalid runtime arguments\n");
    return 2;
  }
  if (!descriptor || descriptor->api_version != CM0_APP_API_VERSION ||
      descriptor->struct_size < sizeof(*descriptor) || !descriptor->id ||
      !descriptor->open ||
      (options.app_id && strcmp(options.app_id, descriptor->id) != 0)) {
    fprintf(stderr, "cm0-app: incompatible application descriptor\n");
    return 2;
  }

  app_exit_gesture_t exit_gesture{};
  // Input deletion callbacks run from the runtime's lv_deinit(), so their
  // state must outlive the runtime, including after a keyboard reconnect.
  app_input_state_t input_state{};
  AppDisplayRuntime runtime;
  const uint32_t runtime_ready = tick_ms();
  lv_indev_t *input = NULL;
  lv_indev_t *keyboard = NULL;
  bool keyboard_present = false;
  lv_display_t *display = create_display(&options, &input, &keyboard,
                                         &keyboard_present);
  if (!display) {
    fprintf(stderr, "cm0-app: cannot initialize %s display\n",
            options.display_backend);
    return 1;
  }
  apply_display_orientation(display, &options);
  const uint32_t display_ready = tick_ms();
  app_running = 1;
  display_alive = 1;
  runtime.set_display(display);
  lv_display_add_event_cb(display, display_deleted, LV_EVENT_DELETE, NULL);
  signal(SIGINT, stop_handler);
  signal(SIGTERM, stop_handler);
  // The default group and polling timer must exist even when the application
  // starts with no keyboard; a later connection uses the same focus set.
  lv_group_t *input_group = lv_group_create();
  if (input_group) lv_group_set_default(input_group);
  input_state.group = input_group;
  input_state.running = &app_running;
  input_state.keyboard_scan_at = lv_tick_get();
  attach_keyboard(&input_state, keyboard, keyboard_present);
  if (input && input_group)
    lv_indev_add_event_cb(input, pointer_focus_event, LV_EVENT_PRESSED,
                          &input_state);
  if (input) {
    const int32_t height = lv_display_get_vertical_resolution(display);
    exit_gesture.input = input;
    exit_gesture.minimum_start_y =
        height - clamp_dimension(height / 12, kExitGestureMinStartZone,
                                 kExitGestureMaxStartZone);
    exit_gesture.required_distance = clamp_dimension(
        height / 10, kExitGestureMinDistance, kExitGestureMaxDistance);
    lv_indev_add_event_cb(input, exit_gesture_input_event, LV_EVENT_PRESSED,
                          &exit_gesture);
    lv_indev_add_event_cb(input, exit_gesture_input_event, LV_EVENT_RELEASED,
                          &exit_gesture);
    lv_indev_add_event_cb(input, exit_gesture_input_event, LV_EVENT_DELETE,
                          &exit_gesture);
  }
  cm0_app_context_t context{create_app_root(), request_exit,
                            const_cast<sig_atomic_t *>(&app_running)};
  if (!context.root) {
    fprintf(stderr, "cm0-app: cannot create application chrome\n");
    if (keyboard) lv_indev_delete(keyboard);
    if (input) lv_indev_delete(input);
    if (input_group) {
      lv_group_set_default(NULL);
      lv_group_delete(input_group);
    }
    return 1;
  }
  AppSession session{*descriptor};
  const uint32_t chrome_ready = tick_ms();
  session.open(context);
  const uint32_t app_ready = tick_ms();
  lv_timer_t *exit_gesture_timer =
      input ? lv_timer_create(exit_gesture_timer_tick, 16, &exit_gesture)
            : NULL;
  lv_timer_t *input_timer = input_group ? lv_timer_create(input_housekeeping, 50, &input_state) : nullptr;
  if (input_timer) input_housekeeping(input_timer);
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(display);
  const uint32_t frame_ready = tick_ms();
  auto scanout_failed = [&] {
#if LV_USE_LINUX_DRM && defined(LV_LINUX_DRM_HAS_SCANOUT_STATUS)
    return display_alive && strcmp(options.display_backend, "drm") == 0 && lv_linux_drm_has_scanout_error(display);
#else
    return false;
#endif
  };
  if (!scanout_failed()) {
    fprintf(stderr,
          "[appkit] UI ready app_id=%s first_frame_ms=%u runtime_ms=%u "
          "display_ms=%u chrome_ms=%u open_ms=%u render_ms=%u\n",
          descriptor->id, frame_ready - startup_started,
          runtime_ready - startup_started,
          display_ready - runtime_ready, chrome_ready - display_ready,
          app_ready - chrome_ready, frame_ready - app_ready);
  }

  lilygo_ui_control_hooks control_hooks{};
  control_hooks.home = [](void *) { app_running = 0; return true; };
  auto *control = lilygo_ui_control_create(descriptor->id, &control_hooks);
  while (app_running && !scanout_failed()) {
    uint32_t delay = lv_timer_handler();
    if (display_alive) lilygo_ui_control_poll(control);
    if (delay < 1)
      delay = 1;
    if (delay > 20)
      delay = 20;
    usleep(delay * 1000U);
  }

  lilygo_ui_control_destroy(control);
  if (exit_gesture_timer)
    lv_timer_delete(exit_gesture_timer);
  if (input_timer) lv_timer_delete(input_timer);
  if (input_group) {
    lv_group_set_default(NULL);
    lv_group_delete(input_group);
  }

  return scanout_failed() ? 1 : 0;
}
