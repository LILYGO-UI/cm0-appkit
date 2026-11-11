#include <cm0/status_bar.h>
#include <cm0/typography.h>

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unistd.h>

namespace fs = std::filesystem;

static void attribute(const fs::path &directory, const char *name,
                      const char *value) {
  std::ofstream file(directory / name);
  assert(file);
  file << value << '\n';
  assert(file.good());
}

static void expect_battery(lv_obj_t *status_bar, const char *text, int level) {
  cm0_status_bar_refresh(status_bar);
  lv_obj_t *label = lv_obj_find_by_name(status_bar, "cm0_status_bar_battery_text");
  lv_obj_t *bar = lv_obj_find_by_name(status_bar, "cm0_status_bar_battery_level");
  assert(label && bar);
  assert(strcmp(lv_label_get_text(label), text) == 0);
  assert(lv_bar_get_value(bar) == level);
}

int main() {
  char root_template[] = "/tmp/lilygo-status-bar-battery-XXXXXX";
  char *root = mkdtemp(root_template);
  assert(root);
  const fs::path battery = fs::path(root) / "BAT0";
  assert(setenv("CM0_POWER_SUPPLY_DIR", root, 1) == 0);
  assert(setenv("CM0_NETWORK_DIR", "/nonexistent-lilygo-test", 1) == 0);
  assert(setenv("CM0_INPUT_DIR", "/nonexistent-lilygo-test", 1) == 0);

  lv_init();
  lv_display_t *display = lv_display_create(568, 1232);
  assert(display);
  lv_obj_t *status_bar = cm0_status_bar_create(lv_screen_active());
  assert(status_bar);

  // The stock K230 BSP has no power_supply entries. Unknown is distinct
  // from an actual 0% report, including after a battery is removed.
  expect_battery(status_bar, "--", 0);
  assert(fs::create_directory(battery));
  attribute(battery, "type", "Battery");
  attribute(battery, "present", "1");
  attribute(battery, "capacity", "0");
  expect_battery(status_bar, "0", 0);
  attribute(battery, "capacity", "72");
  expect_battery(status_bar, "72", 72);
  attribute(battery, "capacity", "100");
  expect_battery(status_bar, "100", 100);
  attribute(battery, "capacity", "101");
  expect_battery(status_bar, "--", 0);
  attribute(battery, "capacity", "unavailable");
  expect_battery(status_bar, "--", 0);
  assert(fs::remove(battery / "capacity"));
  expect_battery(status_bar, "--", 0);
  attribute(battery, "capacity", "72");
  attribute(battery, "present", "0");
  expect_battery(status_bar, "--", 0);
  fs::remove_all(battery);
  expect_battery(status_bar, "--", 0);

  lv_display_delete(display);
  lilygo_ui_fonts_deinit();
  lv_deinit();
  fs::remove_all(root);
  return 0;
}
