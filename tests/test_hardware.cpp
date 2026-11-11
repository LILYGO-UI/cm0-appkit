#include <cm0/hardware.h>
#include <cm0/platform.h>

#ifndef LILYGO_UI_TEST_EXPECT_K230
#define LILYGO_UI_TEST_EXPECT_K230 0
#endif
static_assert(LILYGO_UI_PLATFORM_K230 == LILYGO_UI_TEST_EXPECT_K230,
              "Hardware-only consumers must inherit the selected platform");

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <iterator>
#include <string>

namespace fs = std::filesystem;
using lilygo::ui::BacklightState;
using lilygo::ui::BatteryState;
using lilygo::ui::Hardware;
using lilygo::ui::HardwareCapability;
using lilygo::ui::HardwareError;
using lilygo::ui::HardwarePaths;
using lilygo::ui::VolumeState;

static void make_directory(const fs::path &path) {
  std::error_code error;
  fs::create_directories(path, error);
  assert(!error);
}

static void write_text(const fs::path &path, const std::string &value) {
  std::ofstream file(path);
  assert(file);
  file << value;
  assert(file.good());
}

int main() {
  char template_path[] = "/tmp/lilygo-ui-hardware-XXXXXX";
  char *temporary = mkdtemp(template_path);
  assert(temporary);
  const fs::path root(temporary);
  const fs::path backlight = root / "backlight" / "rm69a10";
  const fs::path battery = root / "power" / "BAT0";
  const fs::path mixer = root / "fake-amixer";
  const fs::path mixer_log = root / "mixer.log";

  make_directory(backlight);
  make_directory(battery);
  // A malformed or unusable class entry must not shadow the real panel.
  for (const auto &entry : {
           std::pair<const char *, const char *>{"00-zero", "0"},
           {"01-overflow", "9223372036854775807"},
           {"02-malformed", "255garbage"}, {"03-negative", "-1"}}) {
    const auto path = root / "backlight" / entry.first;
    make_directory(path);
    write_text(path / "brightness", "0\n");
    write_text(path / "max_brightness", entry.second);
  }
  write_text(backlight / "brightness", "35\n");
  write_text(backlight / "max_brightness", "100\n");
  write_text(battery / "type", "Battery\n");
  write_text(battery / "present", "1\n");
  write_text(battery / "capacity", "42\n");
  write_text(battery / "status", "Charging\n");

  write_text(mixer,
             "#!/bin/sh\n"
             "echo \"$*\" >> \"$LILYGO_TEST_MIXER_LOG\"\n"
             "if [ \"$3\" = get ]; then\n"
             "  printf '%s\\n' \"Simple mixer control 'Master',0\"\n"
             "  printf '%s\\n' '  Front Left: Playback 47 [54%] [-30.00dB] [on]'\n"
             "fi\n");
  assert(chmod(mixer.c_str(), 0700) == 0);
  assert(setenv("LILYGO_TEST_MIXER_LOG", mixer_log.c_str(), 1) == 0);

  HardwarePaths paths;
  paths.backlight_root = (root / "backlight").string();
  paths.power_supply_root = (root / "power").string();
  paths.amixer_program = mixer.string();
  Hardware hardware(paths);

  lilygo::ui::HardwareCapabilities capabilities;
  assert(hardware.capabilities(&capabilities) == HardwareError::ok);
  assert(lilygo::ui::has_capability(capabilities.supported,
                                    HardwareCapability::backlight));
  assert(lilygo::ui::has_capability(capabilities.supported,
                                    HardwareCapability::battery));
  assert(lilygo::ui::has_capability(capabilities.supported,
                                    HardwareCapability::volume));

  BacklightState backlight_state;
  assert(hardware.read_backlight(&backlight_state) == HardwareError::ok);
  assert(backlight_state.brightness == 35 && backlight_state.maximum == 100);
  assert(backlight_state.writable);
  assert(hardware.set_backlight(76) == HardwareError::ok);
  assert(backlight_state.brightness == 35);
  std::string brightness;
  std::ifstream brightness_file(backlight / "brightness");
  std::getline(brightness_file, brightness);
  assert(brightness == "76");
  assert(hardware.set_backlight(101) == HardwareError::invalid_argument);

  BatteryState battery_state;
  assert(hardware.read_battery(&battery_state) == HardwareError::ok);
  assert(battery_state.present && battery_state.charging &&
         battery_state.capacity_percent == 42);
  write_text(battery / "present", "0\n");
  assert(hardware.read_battery(&battery_state) == HardwareError::ok);
  assert(!battery_state.present && battery_state.capacity_percent == 42);
  write_text(battery / "present", "1\n");

  VolumeState volume_state;
  assert(hardware.read_volume(&volume_state) == HardwareError::ok);
  assert(volume_state.percent == 54 && !volume_state.muted);
  assert(hardware.set_volume(63) == HardwareError::ok);
  assert(hardware.set_muted(true) == HardwareError::ok);
  std::ifstream mixer_log_file(mixer_log);
  const std::string log((std::istreambuf_iterator<char>(mixer_log_file)), {});
  assert(log.find("-D default get Master") != std::string::npos);
  assert(log.find("-D default sset Master 63%") != std::string::npos);
  assert(log.find("-D default sset Master mute") != std::string::npos);

  assert(hardware.read_backlight(nullptr) == HardwareError::invalid_argument);
  assert(hardware.read_battery(nullptr) == HardwareError::invalid_argument);
  assert(hardware.read_volume(nullptr) == HardwareError::invalid_argument);
  assert(std::string(lilygo::ui::hardware_error_string(
             HardwareError::permission_denied)) == "permission_denied");

  Hardware missing(HardwarePaths {
      (root / "missing-backlight").string(),
      (root / "missing-power").string(),
      (root / "missing-amixer").string(),
      "default",
      "Master",
  });
  assert(missing.read_backlight(&backlight_state) ==
         HardwareError::unavailable);
  assert(missing.read_battery(&battery_state) == HardwareError::unavailable);
  assert(missing.read_volume(&volume_state) == HardwareError::unsupported);

  make_directory(root / "empty-power");
  HardwarePaths empty_paths = paths;
  empty_paths.power_supply_root = (root / "empty-power").string();
  Hardware empty_power(empty_paths);
  assert(empty_power.capabilities(&capabilities) == HardwareError::ok);
  assert(!lilygo::ui::has_capability(capabilities.supported,
                                     HardwareCapability::battery));

  fs::remove_all(backlight);
  assert(hardware.read_backlight(&backlight_state) == HardwareError::unsupported);
  assert(hardware.capabilities(&capabilities) == HardwareError::ok);
  assert(!lilygo::ui::has_capability(capabilities.supported,
                                     HardwareCapability::backlight));

  std::error_code error;
  fs::remove_all(root, error);
  return 0;
}
