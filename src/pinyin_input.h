#pragma once

#include "pinyin_dictionary.h"
#include <lvgl.h>
#include <array>

namespace lilygo::input {

class PinyinInput {
 public:
  lv_obj_t *panel() const { return panel_; }
  lv_obj_t *field() const { return spelling_.empty() ? nullptr : editor_; }
  void focus(lv_obj_t *editor, lv_obj_t *keyboard);
  void blur();
  bool toggle(lv_obj_t *editor, lv_obj_t *keyboard);
  void watch_keyboard(lv_obj_t *keyboard);
  bool key(lv_obj_t *field, uint32_t key, lv_obj_t *keyboard);
  void maintain();

 private:
  static void software_key(lv_event_t *event);
  static void switch_clicked(lv_event_t *event);
  static void target_lost(lv_event_t *event);
  static void candidate_pressed(lv_event_t *event);
  bool eligible(lv_obj_t *field, lv_obj_t *keyboard) const;
  void refresh_default();
  void clear_spelling();
  void update_words();
  void select(size_t index);
  void insert_raw(std::string value);
  void change_page(bool next);
  void create_panel();
  void render();
  void render_mode();
  void position_panel();

  PinyinDictionary dictionary_;
  bool checked_default_ = false;
  bool default_pinyin_ = false;
  bool use_pinyin_ = false;
  uint32_t last_check_ = 0;
  lv_obj_t *editor_ = nullptr;
  lv_obj_t *keyboard_ = nullptr;
  bool keyboard_was_visible_ = false;
  lv_obj_t *panel_ = nullptr;
  lv_obj_t *reading_ = nullptr;
  lv_obj_t *mode_label_ = nullptr;
  lv_obj_t *matrix_ = nullptr;
  std::string spelling_;
  std::vector<std::string> words_;
  size_t consumed_ = 0;
  size_t offset_ = 0;
  size_t page_size_ = 3;
  // LVGL borrows this map and its strings until the next render.
  std::array<std::string, 3> labels_;
  std::array<const char *, 6> map_{};
};

} // namespace lilygo::input
