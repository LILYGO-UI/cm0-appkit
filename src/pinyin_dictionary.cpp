#include "pinyin_dictionary.h"

#include <algorithm>
#include <cstdlib>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace lilygo::input {
namespace {
constexpr std::string_view header = "LILYGO_PINYIN_1\n";
constexpr const char *default_table = "/usr/share/lilygo-ui/input-methods/pinyin-v1.tsv";

// A typed apostrophe must fall on a real syllable boundary. Other boundaries
// can be omitted (xi'an selects 西安, while xian also offers single syllables).
bool matches_reading(std::string_view input, std::string_view reading) {
  for (char c : input) {
    if (c != '\'' && !reading.empty() && reading.front() == '\'') reading.remove_prefix(1);
    if (reading.empty() || reading.front() != c) return false;
    reading.remove_prefix(1);
  }
  return reading.empty();
}
} // namespace

PinyinDictionary::~PinyinDictionary() {
  if (!file_.empty()) munmap(const_cast<char *>(file_.data()), file_.size());
}

bool PinyinDictionary::load() {
  if (available()) return true;
  const char *path = std::getenv("LILYGO_UI_PINYIN_DICTIONARY");
  int fd = open(path && *path ? path : default_table, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  struct stat st{};
  if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > static_cast<off_t>(header.size())) {
    auto size = static_cast<size_t>(st.st_size);
    void *map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map != MAP_FAILED) {
      std::string_view contents(static_cast<const char *>(map), size);
      if (contents.substr(0, header.size()) == header && contents.back() == '\n') file_ = contents;
      else munmap(map, size);
    }
  }
  close(fd);
  return !file_.empty();
}

std::vector<std::string> PinyinDictionary::lookup(std::string_view spelling) const {
  std::vector<std::string> words;
  if (file_.empty() || spelling.empty()) return words;
  std::string prefix;
  for (char c : spelling) if (c != '\'') prefix += c;
  prefix += '\t'; // distinguishes ni from nia
  // Binary search on record boundaries without indexing the whole file on startup.
  size_t lo = header.size(), hi = file_.size();
  while (lo < hi) {
    size_t start = lo + (hi - lo) / 2;
    while (start > lo && file_[start - 1] != '\n') --start;
    if (file_.substr(start, prefix.size()) < prefix) lo = file_.find('\n', start) + 1;
    else hi = start;
  }
  while (file_.substr(lo, prefix.size()) == prefix) {
    size_t end = file_.find('\n', lo);
    auto row = file_.substr(lo + prefix.size(), end - lo - prefix.size());
    size_t tab = row.find('\t');
    if (tab != row.npos && matches_reading(spelling, row.substr(0, tab))) {
      auto word = row.substr(tab + 1);
      if (!word.empty() && std::find(words.begin(), words.end(), word) == words.end())
        words.emplace_back(word);
    }
    lo = end + 1;
  }
  return words;
}
} // namespace lilygo::input
