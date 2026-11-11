#ifndef LILYGO_UI_HARDWARE_H
#define LILYGO_UI_HARDWARE_H

#include <cstdint>
#include <string>

namespace lilygo::ui {

/** Result of a hardware capability or operation request.
 *
 * Hardware is optional across LILYGO product profiles. Applications should
 * treat unsupported and unavailable as normal runtime states and adapt their
 * UI instead of checking the board profile at compile time.
 */
enum class HardwareError {
  ok = 0,
  unsupported,
  unavailable,
  permission_denied,
  invalid_argument,
  busy,
  io_error,
};

const char *hardware_error_string(HardwareError error) noexcept;

enum class HardwareCapability : std::uint32_t {
  none = 0,
  backlight = 1u << 0,
  battery = 1u << 1,
  volume = 1u << 2,
};

constexpr HardwareCapability operator|(HardwareCapability left,
                                       HardwareCapability right) noexcept {
  return static_cast<HardwareCapability>(
      static_cast<std::uint32_t>(left) | static_cast<std::uint32_t>(right));
}

constexpr HardwareCapability operator&(HardwareCapability left,
                                       HardwareCapability right) noexcept {
  return static_cast<HardwareCapability>(
      static_cast<std::uint32_t>(left) & static_cast<std::uint32_t>(right));
}

constexpr bool has_capability(HardwareCapability capabilities,
                              HardwareCapability capability) noexcept {
  return (capabilities & capability) != HardwareCapability::none;
}

struct HardwarePaths {
  /** Linux backlight class directory, normally /sys/class/backlight. */
  std::string backlight_root = "/sys/class/backlight";
  /** Linux power_supply class directory, normally /sys/class/power_supply. */
  std::string power_supply_root = "/sys/class/power_supply";
  /** Optional ALSA mixer utility. The default uses native ALSA when built in;
   * a custom program/path selects the command adapter, including test mocks. */
  std::string amixer_program = "amixer";
  /** ALSA card. Native ALSA discovers playback cards when set to default. */
  std::string alsa_card = "default";
  /** ALSA mixer control. Native ALSA discovers playback controls when set to
   * Master, including split DACL/DACR codecs without a Master control. */
  std::string alsa_control = "Master";
};

struct HardwareCapabilities {
  HardwareCapability supported = HardwareCapability::none;
};

struct BacklightState {
  int brightness = -1;
  int maximum = -1;
  /** Whether the calling process can adjust this backlight. */
  bool writable = false;
};

struct BatteryState {
  bool present = false;
  bool charging = false;
  /** -1 means that the driver does not expose a valid percentage. */
  int capacity_percent = -1;
};

struct VolumeState {
  int percent = -1;
  bool muted = false;
};

/**
 * Small, synchronous Linux hardware facade shared by independent apps.
 *
 * The default constructor reads standard Linux class interfaces and uses
 * native ALSA where available, with an amixer adapter otherwise. HardwarePaths
 * exists for board profiles,
 * deterministic host tests, and systems that expose a non-default mixer.
 * No LVGL, AppKit runtime, or application code is required by this API.
 */
class Hardware final {
 public:
  Hardware();
  explicit Hardware(HardwarePaths paths);

  const HardwarePaths &paths() const noexcept { return paths_; }

  HardwareError capabilities(HardwareCapabilities *result) const noexcept;

  HardwareError read_backlight(BacklightState *result) const noexcept;
  HardwareError set_backlight(int brightness) const noexcept;

  HardwareError read_battery(BatteryState *result) const noexcept;

  HardwareError read_volume(VolumeState *result) const noexcept;
  HardwareError set_volume(int percent) const noexcept;
  HardwareError set_muted(bool muted) const noexcept;

 private:
  HardwarePaths paths_;
};

}  // namespace lilygo::ui

#endif
