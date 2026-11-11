#include <cm0/hardware.h>

#include <algorithm>
#include <cmath>
#include <vector>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <utility>

#if defined(LILYGO_UI_HARDWARE_HAS_ALSA) && LILYGO_UI_HARDWARE_HAS_ALSA
#include <alsa/asoundlib.h>
#endif

namespace lilygo::ui {
namespace {

std::string join_path(const std::string &root, const char *entry,
                     const char *attribute = nullptr) {
  std::string path = root;
  if (!path.empty() && path.back() != '/') path.push_back('/');
  path += entry;
  if (attribute) {
    path.push_back('/');
    path += attribute;
  }
  return path;
}

bool is_directory(const std::string &path) {
  struct stat info {};
  return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool read_text_file(const std::string &path, std::string *result) {
  if (!result) return false;
  FILE *file = std::fopen(path.c_str(), "r");
  if (!file) return false;

  char buffer[256];
  result->clear();
  while (std::fgets(buffer, sizeof(buffer), file)) *result += buffer;
  const int close_result = std::fclose(file);
  if (close_result != 0 || result->empty()) return false;

  while (!result->empty()) {
    const char last = result->back();
    if (last != '\n' && last != '\r' && last != ' ' && last != '\t') break;
    result->pop_back();
  }
  return !result->empty();
}

bool parse_integer(const std::string &text, int *result) {
  if (!result || text.empty()) return false;
  errno = 0;
  char *end = nullptr;
  const long value = std::strtol(text.c_str(), &end, 10);
  if (errno != 0 || end == text.c_str() || *end != '\0' || value < INT_MIN ||
      value > INT_MAX)
    return false;
  *result = static_cast<int>(value);
  return true;
}

bool read_integer_file(const std::string &path, int *result) {
  std::string text;
  return read_text_file(path, &text) && parse_integer(text, result);
}

HardwareError errno_error() {
  if (errno == EACCES || errno == EPERM || errno == EROFS)
    return HardwareError::permission_denied;
  if (errno == EBUSY) return HardwareError::busy;
  if (errno == ENOENT || errno == ENODEV || errno == ENXIO)
    return HardwareError::unavailable;
  return HardwareError::io_error;
}

HardwareError write_integer_file(const std::string &path, int value) {
  FILE *file = std::fopen(path.c_str(), "w");
  if (!file) return errno_error();
  const int written = std::fprintf(file, "%d\n", value);
  const int close_result = std::fclose(file);
  if (written < 0 || close_result != 0) return errno_error();
  return HardwareError::ok;
}

template <typename Callback>
bool for_each_entry(const std::string &root, Callback callback) {
  DIR *directory = opendir(root.c_str());
  if (!directory) return false;
  struct dirent *entry;
  while ((entry = readdir(directory)) != nullptr) {
    if (entry->d_name[0] == '.') continue;
    if (!callback(entry->d_name)) {
      closedir(directory);
      return true;
    }
  }
  closedir(directory);
  return true;
}

bool find_backlight(const std::string &root, std::string *device) {
  if (!device) return false;
  device->clear();
  std::vector<std::string> candidates;
  const bool found_root = for_each_entry(root, [&](const char *entry) {
    candidates.push_back(join_path(root, entry));
    return true;
  });
  std::sort(candidates.begin(), candidates.end());
  for (const auto &path : candidates) {
    int brightness = -1;
    int maximum = -1;
    if (!is_directory(path) ||
        !read_integer_file(join_path(path, "brightness"), &brightness) ||
        !read_integer_file(join_path(path, "max_brightness"), &maximum) ||
        maximum <= 0 || brightness < 0 || brightness > maximum)
      continue;
    // Prefer a controllable backlight if another valid entry is read-only.
    if (device->empty()) *device = path;
    if (access(join_path(path, "brightness").c_str(), W_OK) == 0) {
      *device = path;
      break;
    }
  }
  return found_root;
}

bool is_battery_entry(const std::string &root, const char *entry) {
  std::string type;
  return read_text_file(join_path(root, entry, "type"), &type) &&
         type == "Battery";
}

bool find_battery(const std::string &root, std::string *device) {
  if (!device) return false;
  device->clear();
  return for_each_entry(root, [&](const char *entry) {
    if (!is_battery_entry(root, entry)) return true;
    const std::string path = join_path(root, entry);
    *device = path;
    return false;
  });
}

bool find_any_battery(const std::string &root) {
  bool found = false;
  for_each_entry(root, [&](const char *entry) {
    if (is_battery_entry(root, entry)) {
      found = true;
      return false;
    }
    return true;
  });
  return found;
}

#if defined(LILYGO_UI_HARDWARE_HAS_ALSA) && LILYGO_UI_HARDWARE_HAS_ALSA

struct Mixer {
    snd_mixer_t *handle = nullptr;

    explicit Mixer(const char *card)
    {
        if (snd_mixer_open(&handle, 0) < 0) return;
        if (snd_mixer_attach(handle, card) < 0 ||
            snd_mixer_selem_register(handle, nullptr, nullptr) < 0 ||
            snd_mixer_load(handle) < 0) {
            snd_mixer_close(handle);
            handle = nullptr;
        }
    }
    ~Mixer() { if (handle) snd_mixer_close(handle); }
    Mixer(const Mixer &) = delete;
    Mixer &operator=(const Mixer &) = delete;
};

snd_mixer_elem_t *find_element(snd_mixer_t *mixer, const std::string &name)
{
    for (auto *element = snd_mixer_first_elem(mixer); element;
         element = snd_mixer_elem_next(element)) {
        if (snd_mixer_selem_is_active(element) &&
            snd_mixer_selem_get_index(element) == 0 &&
            snd_mixer_selem_has_playback_volume(element) &&
            name == snd_mixer_selem_get_name(element)) return element;
    }
    return nullptr;
}

// Use the playback endpoint rather than capture gain or unrelated mixer paths.
// ES8389 exposes left/right DACs as two independent simple mixer elements.
std::vector<std::string> playback_elements(snd_mixer_t *mixer)
{
    // Standard ALSA mixer names omit the Playback suffix, while codec ASoC
    // controls retain it. Try both forms so desktop cards work with either
    // USB/HDMI mixers or the CM0's ES8389/ES8311 controls.
    for (const char *name : {"Master", "Master Playback Volume", "Speaker",
                             "Speaker Playback Volume", "Headphone",
                             "Headphone Playback Volume", "PCM", "PCM Playback Volume",
                             "DAC", "DAC Playback Volume"}) {
        if (find_element(mixer, name)) return {name};
    }
    /* The CM0 ES8389 driver exposes its DAC channels as the short simple
     * mixer names DACL/DACR.  Some ALSA revisions append "Playback Volume";
     * accept both forms so the target board and desktop codecs share the
     * same path. */
    for (const auto &pair : {std::pair<const char *, const char *>{"DACL", "DACR"},
                             std::pair<const char *, const char *>{"DACL Playback Volume", "DACR Playback Volume"}}) {
        if (find_element(mixer, pair.first) && find_element(mixer, pair.second))
            return {pair.first, pair.second};
    }
    return {};
}

struct VolumeRange {
    long minimum = 0;
    long maximum = 0;
    bool decibels = false;
};

VolumeRange volume_range(snd_mixer_elem_t *element)
{
    VolumeRange range;
    if (snd_mixer_selem_get_playback_dB_range(element, &range.minimum,
                                             &range.maximum) >= 0 &&
        range.minimum < range.maximum) {
        // Hardware gain above unity can clip; 100% is at most 0 dB.
        range.maximum = std::min(0L, range.maximum);
        if (range.minimum < range.maximum) {
            range.decibels = true;
            return range;
        }
    }
    snd_mixer_selem_get_playback_volume_range(element, &range.minimum,
                                             &range.maximum);
    return range;
}

double volume_fraction(long value, const VolumeRange &range)
{
    if (range.minimum >= range.maximum) return 0;
    if (!range.decibels)
        return static_cast<double>(value - range.minimum) /
               static_cast<double>(range.maximum - range.minimum);
    // Cubic amplitude mapping, as used by ALSA's perceptual volume sliders.
    const double minimum = std::pow(10.0, (range.minimum - range.maximum) / 6000.0);
    return (std::pow(10.0, (value - range.maximum) / 6000.0) - minimum) /
           (1.0 - minimum);
}

bool read_volume(snd_mixer_t *mixer, const std::vector<std::string> &names,
                 VolumeState *state)
{
    double total = 0;
    unsigned int channels = 0;
    bool all_muted = true;
    for (const auto &name : names) {
        auto *element = find_element(mixer, name);
        if (!element) return false;
        const auto range = volume_range(element);
        if (range.maximum <= range.minimum) return false;
        for (int channel = 0; channel <= SND_MIXER_SCHN_LAST; ++channel) {
            const auto id = static_cast<snd_mixer_selem_channel_id_t>(channel);
            if (!snd_mixer_selem_has_playback_channel(element, id)) continue;
            long value = 0;
            const int result = range.decibels
                ? snd_mixer_selem_get_playback_dB(element, id, &value)
                : snd_mixer_selem_get_playback_volume(element, id, &value);
            if (result < 0) return false;
            int enabled = 1;
            if (snd_mixer_selem_has_playback_switch(element) &&
                snd_mixer_selem_get_playback_switch(element, id, &enabled) < 0)
                return false;
            if (enabled) all_muted = false;
            total += enabled ? std::clamp(volume_fraction(value, range), 0.0, 1.0) : 0.0;
            ++channels;
        }
    }
    if (!channels) return false;
    state->percent = static_cast<int>(std::lround(total * 100 / channels));
    state->muted = all_muted;
    return true;
}

bool write_volume(snd_mixer_t *mixer, const std::vector<std::string> &names,
                  int percent)
{
    for (const auto &name : names) {
        auto *element = find_element(mixer, name);
        if (!element) return false;
        const auto range = volume_range(element);
        if (range.maximum <= range.minimum) return false;
        long value = range.minimum;
        int result = 0;
        if (range.decibels) {
            if (percent > 0) {
                const double minimum = std::pow(10.0, (range.minimum - range.maximum) / 6000.0);
                const double amplitude = minimum + (1.0 - minimum) * percent / 100.0;
                value = range.maximum + static_cast<long>(std::lround(6000.0 * std::log10(amplitude)));
            }
            result = snd_mixer_selem_set_playback_dB_all(element, value, -1);
        } else {
            value += static_cast<long>(std::lround(
                static_cast<double>(range.maximum - range.minimum) * percent / 100.0));
            result = snd_mixer_selem_set_playback_volume_all(element, value);
        }
        if (result < 0) return false;
        if (snd_mixer_selem_has_playback_switch(element) &&
            snd_mixer_selem_set_playback_switch_all(element, percent > 0) < 0)
            return false;
    }
    return true;
}

// Keep card/control discovery in the shared backend so applications do not
// depend on codec names or the ordering of kernel sound cards.
std::vector<std::string> playback_cards(const HardwarePaths &paths)
{
    if (paths.alsa_card != "default") return {paths.alsa_card};
    struct Card { int number; int preference; };
    std::vector<Card> cards;
    int card = -1;
    while (snd_card_next(&card) >= 0 && card >= 0) {
        char *raw_name = nullptr;
        snd_card_get_name(card, &raw_name);
        const std::string name = raw_name ? raw_name : "";
        std::free(raw_name);
        const int preference = name.find("ES8389") != std::string::npos ? 0 :
                               name.find("ES8311") != std::string::npos ? 1 : 2;
        cards.push_back({card, preference});
    }
    std::stable_sort(cards.begin(), cards.end(), [](const Card &a, const Card &b) {
        return a.preference < b.preference;
    });
    std::vector<std::string> names;
    for (const auto &candidate : cards)
        names.push_back("hw:" + std::to_string(candidate.number));
    // The default card may be a plugin with no enumerated hardware card.
    names.push_back("default");
    return names;
}

template <typename Callback>
HardwareError with_playback_mixer(const HardwarePaths &paths, Callback callback)
{
    for (const auto &card : playback_cards(paths)) {
        Mixer mixer(card.c_str());
        if (!mixer.handle) continue;
        const auto names = paths.alsa_control == "Master"
            ? playback_elements(mixer.handle)
            : std::vector<std::string>{paths.alsa_control};
        VolumeState state;
        if (names.empty() || !read_volume(mixer.handle, names, &state)) continue;
        return callback(mixer.handle, names, state);
    }
    return HardwareError::unavailable;
}

HardwareError native_read_volume(const HardwarePaths &paths, VolumeState *state)
{
    return with_playback_mixer(paths,
        [&](snd_mixer_t *, const std::vector<std::string> &, const VolumeState &value) {
            *state = value;
            return HardwareError::ok;
        });
}

HardwareError native_set_volume(const HardwarePaths &paths, int percent)
{
    return with_playback_mixer(paths,
        [&](snd_mixer_t *mixer, const std::vector<std::string> &names, const VolumeState &) {
            return write_volume(mixer, names, percent)
                ? HardwareError::ok : HardwareError::io_error;
        });
}

HardwareError native_set_muted(const HardwarePaths &paths, bool muted)
{
    return with_playback_mixer(paths,
        [&](snd_mixer_t *mixer, const std::vector<std::string> &names, const VolumeState &) {
            for (const auto &name : names) {
                auto *element = find_element(mixer, name);
                if (!element || !snd_mixer_selem_has_playback_switch(element))
                    return HardwareError::unsupported;
            }
            for (const auto &name : names) {
                if (snd_mixer_selem_set_playback_switch_all(
                        find_element(mixer, name), !muted) < 0)
                    return HardwareError::io_error;
            }
            return HardwareError::ok;
        });
}

#endif

std::string shell_quote(const std::string &value) {
  std::string quoted("'");
  for (const char character : value) {
    if (character == '\'')
      quoted += "'\\''";
    else
      quoted.push_back(character);
  }
  quoted.push_back('\'');
  return quoted;
}

bool executable_on_path(const std::string &program) {
  if (program.empty()) return false;
  if (program.find('/') != std::string::npos)
    return access(program.c_str(), X_OK) == 0;

  const char *path_environment = std::getenv("PATH");
  if (!path_environment) return false;
  std::string paths(path_environment);
  size_t begin = 0;
  while (begin <= paths.size()) {
    const size_t separator = paths.find(':', begin);
    const std::string directory =
        paths.substr(begin, separator == std::string::npos ? std::string::npos
                                                              : separator - begin);
    const std::string candidate =
        (directory.empty() ? "." : directory) + "/" + program;
    if (access(candidate.c_str(), X_OK) == 0) return true;
    if (separator == std::string::npos) break;
    begin = separator + 1;
  }
  return false;
}

HardwareError run_amixer(const HardwarePaths &paths, const char *operation,
                         const char *value, std::string *output) {
  if (!executable_on_path(paths.amixer_program))
    return HardwareError::unsupported;
  std::string command = shell_quote(paths.amixer_program) + " -D " +
                        shell_quote(paths.alsa_card) + " " + operation + " " +
                        shell_quote(paths.alsa_control);
  if (value) command += " " + shell_quote(value);
  command += " 2>&1";

  FILE *pipe = popen(command.c_str(), "r");
  if (!pipe) return errno_error();
  if (output) output->clear();
  char buffer[512];
  while (std::fgets(buffer, sizeof(buffer), pipe)) {
    if (output) *output += buffer;
  }
  const int status = pclose(pipe);
  if (status == -1) return errno_error();
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    if (WIFEXITED(status) && WEXITSTATUS(status) == 127)
      return HardwareError::unsupported;
    return HardwareError::unavailable;
  }
  return HardwareError::ok;
}

bool parse_percent(const std::string &text, int *percent) {
  if (!percent) return false;
  for (size_t cursor = 0; cursor < text.size(); ++cursor) {
    if (text[cursor] != '%') continue;
    size_t end = cursor;
    while (end > 0 && text[end - 1] >= '0' && text[end - 1] <= '9') --end;
    if (end == cursor) continue;
    int value = 0;
    if (parse_integer(text.substr(end, cursor - end), &value) && value >= 0 &&
        value <= 100) {
      *percent = value;
      return true;
    }
  }
  return false;
}

bool parse_mute(const std::string &text, bool *muted) {
  if (!muted) return false;
  const size_t on = text.find("[on]");
  const size_t off = text.find("[off]");
  if (on == std::string::npos && off == std::string::npos) return false;
  *muted = off != std::string::npos && (on == std::string::npos || off < on);
  return true;
}

}  // namespace

const char *hardware_error_string(HardwareError error) noexcept {
  switch (error) {
    case HardwareError::ok:
      return "ok";
    case HardwareError::unsupported:
      return "unsupported";
    case HardwareError::unavailable:
      return "unavailable";
    case HardwareError::permission_denied:
      return "permission_denied";
    case HardwareError::invalid_argument:
      return "invalid_argument";
    case HardwareError::busy:
      return "busy";
    case HardwareError::io_error:
      return "io_error";
  }
  return "io_error";
}

Hardware::Hardware() = default;

Hardware::Hardware(HardwarePaths paths) : paths_(std::move(paths)) {}

HardwareError Hardware::capabilities(HardwareCapabilities *result) const noexcept {
  if (!result) return HardwareError::invalid_argument;
  result->supported = HardwareCapability::none;

  std::string device;
  if (find_backlight(paths_.backlight_root, &device) && !device.empty())
    result->supported = result->supported | HardwareCapability::backlight;
  if ((find_battery(paths_.power_supply_root, &device) && !device.empty()) ||
      find_any_battery(paths_.power_supply_root))
    result->supported = result->supported | HardwareCapability::battery;
  VolumeState volume;
  if (read_volume(&volume) == HardwareError::ok)
    result->supported = result->supported | HardwareCapability::volume;
  return HardwareError::ok;
}

HardwareError Hardware::read_backlight(BacklightState *result) const noexcept {
  if (!result) return HardwareError::invalid_argument;
  *result = BacklightState {};
  std::string device;
  if (!is_directory(paths_.backlight_root)) return HardwareError::unavailable;
  if (!find_backlight(paths_.backlight_root, &device) || device.empty())
    return HardwareError::unsupported;
  if (!read_integer_file(join_path(device, "brightness"), &result->brightness) ||
      !read_integer_file(join_path(device, "max_brightness"), &result->maximum))
    return errno_error();
  if (result->maximum <= 0 || result->brightness < 0 ||
      result->brightness > result->maximum)
    return HardwareError::io_error;
  result->writable = access(join_path(device, "brightness").c_str(), W_OK) == 0;
  return HardwareError::ok;
}

HardwareError Hardware::set_backlight(int brightness) const noexcept {
  BacklightState state;
  const HardwareError read_result = read_backlight(&state);
  if (read_result != HardwareError::ok) return read_result;
  if (brightness < 0 || brightness > state.maximum)
    return HardwareError::invalid_argument;
  std::string device;
  if (!find_backlight(paths_.backlight_root, &device) || device.empty())
    return HardwareError::unsupported;
  return write_integer_file(join_path(device, "brightness"), brightness);
}

HardwareError Hardware::read_battery(BatteryState *result) const noexcept {
  if (!result) return HardwareError::invalid_argument;
  *result = BatteryState {};
  if (!is_directory(paths_.power_supply_root))
    return HardwareError::unavailable;
  std::string device;
  if (!find_battery(paths_.power_supply_root, &device) || device.empty()) {
    return find_any_battery(paths_.power_supply_root)
               ? HardwareError::unavailable
               : HardwareError::unsupported;
  }
  result->present = true;
  int present = 1;
  if (read_integer_file(join_path(device, "present"), &present))
    result->present = present != 0;
  int capacity = -1;
  if (read_integer_file(join_path(device, "capacity"), &capacity) &&
      capacity >= 0 && capacity <= 100)
    result->capacity_percent = capacity;
  std::string status;
  if (read_text_file(join_path(device, "status"), &status))
    result->charging = status == "Charging" || status == "Full";
  return HardwareError::ok;
}

HardwareError Hardware::read_volume(VolumeState *result) const noexcept {
  if (!result) return HardwareError::invalid_argument;
  *result = VolumeState {};
#if defined(LILYGO_UI_HARDWARE_HAS_ALSA) && LILYGO_UI_HARDWARE_HAS_ALSA
  if (paths_.amixer_program == "amixer") return native_read_volume(paths_, result);
#endif
  std::string output;
  const HardwareError command_result =
      run_amixer(paths_, "get", nullptr, &output);
  if (command_result != HardwareError::ok) return command_result;
  if (!parse_percent(output, &result->percent)) return HardwareError::io_error;
  parse_mute(output, &result->muted);
  return HardwareError::ok;
}

HardwareError Hardware::set_volume(int percent) const noexcept {
  if (percent < 0 || percent > 100) return HardwareError::invalid_argument;
#if defined(LILYGO_UI_HARDWARE_HAS_ALSA) && LILYGO_UI_HARDWARE_HAS_ALSA
  if (paths_.amixer_program == "amixer") return native_set_volume(paths_, percent);
#endif
  const std::string value = std::to_string(percent) + "%";
  return run_amixer(paths_, "sset", value.c_str(), nullptr);
}

HardwareError Hardware::set_muted(bool muted) const noexcept {
#if defined(LILYGO_UI_HARDWARE_HAS_ALSA) && LILYGO_UI_HARDWARE_HAS_ALSA
  if (paths_.amixer_program == "amixer") return native_set_muted(paths_, muted);
#endif
  return run_amixer(paths_, "sset", muted ? "mute" : "unmute", nullptr);
}

}  // namespace lilygo::ui
