#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lilygo::input {

// The optional runtime owns the read-only table. Its mapped pages can be
// shared by applications and an atomic package upgrade preserves active maps.
class PinyinDictionary {
 public:
  PinyinDictionary() = default;
  PinyinDictionary(const PinyinDictionary &) = delete;
  PinyinDictionary &operator=(const PinyinDictionary &) = delete;
  ~PinyinDictionary();
  bool load();
  bool available() const { return !file_.empty(); }
  std::vector<std::string> lookup(std::string_view spelling) const;

 private:
  std::string_view file_;
};

} // namespace lilygo::input
