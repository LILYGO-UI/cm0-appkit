#include "pinyin_input.h"
#include <cm0/input.h>
#include <cm0/typography.h>

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <fstream>

namespace lilygo::input {
namespace {
constexpr size_t max_spelling = 64;
constexpr int32_t mode_width = 56;
constexpr int32_t mode_height = 44;
constexpr int32_t candidates_height = 96;

bool is_letter(uint32_t key) { return key >= 'a' && key <= 'z'; }

uint32_t software_key_code(const char *text) {
  if (!text || !*text) return 0;
  if (!text[1]) return static_cast<unsigned char>(text[0]);
  if (!strcmp(text, LV_SYMBOL_BACKSPACE)) return LV_KEY_BACKSPACE;
  if (!strcmp(text, LV_SYMBOL_OK) || !strcmp(text, LV_SYMBOL_NEW_LINE) || !strcmp(text, "Enter")) return LV_KEY_ENTER;
  if (!strcmp(text, LV_SYMBOL_CLOSE) || !strcmp(text, LV_SYMBOL_KEYBOARD)) return LV_KEY_ESC;
  if (!strcmp(text, LV_SYMBOL_LEFT)) return LV_KEY_LEFT;
  if (!strcmp(text, LV_SYMBOL_RIGHT)) return LV_KEY_RIGHT;
  return 0; // mode buttons and custom macros belong to the application
}
} // namespace

bool PinyinInput::eligible(lv_obj_t *field, lv_obj_t *keyboard) const {
  if (!field || !lv_obj_has_class(field, &lv_textarea_class) || lv_textarea_get_password_mode(field) ||
      lv_textarea_get_accepted_chars(field) || !lv_obj_is_visible(field)) return false;
  for (auto *obj = field; obj; obj = lv_obj_get_parent(obj))
    if (lv_obj_has_state(obj, LV_STATE_DISABLED)) return false;
  if (!keyboard) return true;
  auto mode = lv_keyboard_get_mode(keyboard);
  return mode == LV_KEYBOARD_MODE_TEXT_LOWER || mode == LV_KEYBOARD_MODE_TEXT_UPPER || mode == LV_KEYBOARD_MODE_SPECIAL;
}

void PinyinInput::watch_keyboard(lv_obj_t *keyboard) {
  for (uint32_t i = 0; i < lv_obj_get_event_count(keyboard); ++i) {
    if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(keyboard, i)) == software_key) return;
  }
  lv_obj_add_event_cb(keyboard, software_key,
                      static_cast<lv_event_code_t>(LV_EVENT_VALUE_CHANGED | LV_EVENT_PREPROCESS), this);
}

void PinyinInput::software_key(lv_event_t *event) {
  auto *self = static_cast<PinyinInput *>(lv_event_get_user_data(event));
  auto *keyboard = lv_event_get_current_target_obj(event);
  const auto id = lv_buttonmatrix_get_selected_button(keyboard);
  if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
  const auto key = software_key_code(lv_buttonmatrix_get_button_text(keyboard, id));
  if (key && self->key(lv_keyboard_get_textarea(keyboard), key, keyboard)) lv_event_stop_processing(event);
}

// Settings supplies the default. Only a changed default replaces a local
// choice. Defer external changes until the user's current spelling is done.
void PinyinInput::refresh_default() {
  if (!spelling_.empty() || (checked_default_ && lv_tick_elaps(last_check_) < 1000)) return;
  last_check_ = lv_tick_get();
  dictionary_.load();
  const char *xdg = std::getenv("XDG_CONFIG_HOME");
  const char *home = std::getenv("HOME");
  std::string dir;
  if (xdg && xdg[0] == '/') dir = xdg;
  else if (home && home[0] == '/') dir = std::string(home) + "/.config";
  std::string method;
  if (!dir.empty()) {
    std::ifstream config(dir + "/lilygo-ui/input-method");
    std::getline(config, method);
  }
  const bool selected = method == "pinyin";
  if (!checked_default_ || selected != default_pinyin_) {
    default_pinyin_ = use_pinyin_ = selected;
    render_mode();
  }
  checked_default_ = true;
}

void PinyinInput::focus(lv_obj_t *editor, lv_obj_t *keyboard) {
  if (!eligible(editor, keyboard)) { blur(); return; }
  if (editor != editor_ || keyboard != keyboard_) blur();
  refresh_default();
  if (!dictionary_.available() || editor_) return;
  editor_ = editor;
  keyboard_ = keyboard;
  keyboard_was_visible_ = keyboard && lv_obj_is_visible(keyboard);
  lv_obj_add_event_cb(editor_, target_lost, LV_EVENT_DEFOCUSED, this);
  lv_obj_add_event_cb(editor_, target_lost, LV_EVENT_DELETE, this);
  if (keyboard_) lv_obj_add_event_cb(keyboard_, target_lost, LV_EVENT_DELETE, this);
  render();
}

void PinyinInput::target_lost(lv_event_t *event) {
  static_cast<PinyinInput *>(lv_event_get_user_data(event))->blur();
}

void PinyinInput::blur() {
  if (!editor_) return;
  lv_obj_remove_event_cb_with_user_data(editor_, target_lost, this);
  if (keyboard_) lv_obj_remove_event_cb_with_user_data(keyboard_, target_lost, this);
  editor_ = keyboard_ = nullptr;
  spelling_.clear();
  words_.clear();
  if (panel_) lv_obj_add_flag(panel_, LV_OBJ_FLAG_HIDDEN);
}

void PinyinInput::clear_spelling() {
  spelling_.clear();
  words_.clear();
  render();
}

bool PinyinInput::toggle(lv_obj_t *editor, lv_obj_t *keyboard) {
  focus(editor, keyboard);
  if (!editor_) return false;
  use_pinyin_ = !use_pinyin_;
  render_mode();
  if (!use_pinyin_ && !spelling_.empty()) insert_raw(spelling_);
  return true;
}

void PinyinInput::switch_clicked(lv_event_t *event) {
  auto *self = static_cast<PinyinInput *>(lv_event_get_user_data(event));
  cm0_input_toggle_language(self->editor_);
}

bool PinyinInput::key(lv_obj_t *editor, uint32_t key, lv_obj_t *keyboard) {
  focus(editor, keyboard);
  if (!editor_ || !use_pinyin_ || (spelling_.empty() && !is_letter(key))) return false;
  if (is_letter(key) || key == '\'') {
    if (spelling_.size() == max_spelling) {
      insert_raw(spelling_ + static_cast<char>(key));
      return true;
    }
    spelling_.push_back(static_cast<char>(key));
    update_words();
    return true;
  }
  if (key == LV_KEY_BACKSPACE) {
    spelling_.pop_back();
    if (spelling_.empty()) clear_spelling();
    else update_words();
  } else if (key == LV_KEY_ESC) {
    clear_spelling();
  } else if (key == LV_KEY_LEFT || key == LV_KEY_RIGHT) {
    change_page(key == LV_KEY_RIGHT);
  } else if (key == ' ' || (key >= '1' && key < '1' + page_size_)) {
    select(key == ' ' ? 0 : key - '1');
  } else if (key == LV_KEY_ENTER) {
    insert_raw(spelling_);
  } else if (key >= 32 && key <= 126) {
    insert_raw(spelling_ + static_cast<char>(key));
  } else {
    clear_spelling();
    return false;
  }
  return true;
}

void PinyinInput::update_words() {
  offset_ = 0;
  // For a longer unlisted phrase, commit the longest known prefix and leave
  // the remainder in preedit (nihaoshijie -> 你好 + 世界).
  for (consumed_ = spelling_.size(); consumed_ > 0; --consumed_) {
    words_ = dictionary_.lookup(std::string_view(spelling_).substr(0, consumed_));
    if (!words_.empty()) break;
  }
  if (words_.empty()) {
    words_.push_back(spelling_);
    consumed_ = spelling_.size();
  }
  render();
}

void PinyinInput::select(size_t index) {
  if (spelling_.empty() || offset_ + index >= words_.size()) return;
  maintain();
  if (!field()) return;
  std::string word = words_[offset_ + index];
  auto *target = editor_;
  spelling_.erase(0, consumed_);
  if (!spelling_.empty() && spelling_.front() == '\'') spelling_.erase(0, 1);
  if (spelling_.empty()) clear_spelling();
  else update_words();
  // VALUE_CHANGED handlers may synchronously delete the editor or its parent.
  lv_textarea_add_text(target, word.c_str());
}

void PinyinInput::insert_raw(std::string value) {
  auto *target = editor_;
  clear_spelling();
  lv_textarea_add_text(target, value.c_str());
}

void PinyinInput::change_page(bool next) {
  if (next && offset_ + page_size_ < words_.size()) offset_ += page_size_;
  if (!next && offset_ >= page_size_) offset_ -= page_size_;
  render();
}

void PinyinInput::candidate_pressed(lv_event_t *event) {
  auto *self = static_cast<PinyinInput *>(lv_event_get_user_data(event));
  auto id = lv_buttonmatrix_get_selected_button(self->matrix_);
  if (self->spelling_.empty() || id == LV_BUTTONMATRIX_BUTTON_NONE) return;
  if (id == 0 || id == self->page_size_ + 1) self->change_page(id != 0);
  else if (id <= self->page_size_) self->select(id - 1);
}

void PinyinInput::create_panel() {
  panel_ = lv_obj_create(lv_layer_top());
  lv_obj_null_on_delete(&panel_);
  lv_obj_set_name_static(panel_, "pinyin_candidates");
  lv_obj_remove_flag(panel_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(panel_, LV_OBJ_FLAG_CLICK_FOCUSABLE);
  lv_obj_set_style_pad_all(panel_, 1, 0);
  lv_obj_set_style_pad_row(panel_, 2, 0);
  lv_obj_set_flex_flow(panel_, LV_FLEX_FLOW_COLUMN);
  auto *header = lv_obj_create(panel_);
  lv_obj_remove_style_all(header);
  lv_obj_set_size(header, LV_PCT(100), mode_height - 4);
  lv_obj_remove_flag(header, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(header, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(header, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  reading_ = lv_label_create(header);
  lv_obj_set_flex_grow(reading_, 1);
  lv_label_set_long_mode(reading_, LV_LABEL_LONG_CLIP);
  if (auto *font = lilygo_ui_font_get(14)) lv_obj_set_style_text_font(reading_, font, 0);
  auto *button = lv_button_create(header);
  lv_obj_set_name_static(button, "pinyin_mode_switch");
  if (lv_obj_get_group(button)) lv_group_remove_obj(button);
  lv_obj_remove_flag(button, LV_OBJ_FLAG_CLICK_FOCUSABLE);
  lv_obj_set_size(button, mode_width - 4, LV_PCT(100));
  lv_obj_set_style_pad_all(button, 0, 0);
  lv_obj_add_event_cb(button, switch_clicked, LV_EVENT_CLICKED, this);
  mode_label_ = lv_label_create(button);
  if (auto *font = lilygo_ui_font_get(22)) lv_obj_set_style_text_font(mode_label_, font, 0);
  lv_obj_center(mode_label_);
  render_mode();
  matrix_ = lv_buttonmatrix_create(panel_);
  if (lv_obj_get_group(matrix_)) lv_group_remove_obj(matrix_);
  lv_obj_remove_flag(matrix_, LV_OBJ_FLAG_CLICK_FOCUSABLE);
  lv_obj_set_width(matrix_, LV_PCT(100));
  lv_obj_set_flex_grow(matrix_, 1);
  lv_obj_set_style_pad_all(matrix_, 0, 0);
  lv_obj_set_style_pad_column(matrix_, 3, 0);
  if (auto *font = lilygo_ui_font_get(22)) lv_obj_set_style_text_font(matrix_, font, LV_PART_ITEMS);
  lv_obj_add_event_cb(matrix_, candidate_pressed, LV_EVENT_VALUE_CHANGED, this);
}

void PinyinInput::render_mode() {
  if (panel_ && mode_label_) lv_label_set_text_static(mode_label_, use_pinyin_ ? "中" : "EN");
}

void PinyinInput::render() {
  if (!panel_) create_panel();
  lv_obj_remove_flag(panel_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(panel_);
  lv_obj_set_flag(matrix_, LV_OBJ_FLAG_HIDDEN, spelling_.empty());
  lv_obj_set_flag(reading_, LV_OBJ_FLAG_HIDDEN, spelling_.empty());
  if (spelling_.empty()) {
    position_panel();
    return;
  }
  auto width = lv_display_get_horizontal_resolution(lv_obj_get_display(editor_));
  page_size_ = width < 480 ? 2 : 3;
  offset_ -= offset_ % page_size_;
  lv_label_set_text(reading_, spelling_.c_str());
  map_[0] = LV_SYMBOL_LEFT;
  for (size_t i = 0; i < page_size_; ++i) {
    const bool available = offset_ + i < words_.size();
    labels_[i] = available ? std::to_string(i + 1) + " " + words_[offset_ + i] : " ";
    map_[i + 1] = labels_[i].c_str();
  }
  map_[page_size_ + 1] = LV_SYMBOL_RIGHT;
  map_[page_size_ + 2] = "";
  lv_buttonmatrix_set_map(matrix_, map_.data());
  lv_buttonmatrix_clear_button_ctrl_all(matrix_, LV_BUTTONMATRIX_CTRL_DISABLED);
  for (size_t i = 0; i < page_size_; ++i) {
    lv_buttonmatrix_set_button_width(matrix_, i + 1, 3);
    if (offset_ + i >= words_.size()) lv_buttonmatrix_set_button_ctrl(matrix_, i + 1, LV_BUTTONMATRIX_CTRL_DISABLED);
  }
  if (!offset_) lv_buttonmatrix_set_button_ctrl(matrix_, 0, LV_BUTTONMATRIX_CTRL_DISABLED);
  if (offset_ + page_size_ >= words_.size())
    lv_buttonmatrix_set_button_ctrl(matrix_, page_size_ + 1, LV_BUTTONMATRIX_CTRL_DISABLED);
  position_panel();
}

void PinyinInput::position_panel() {
  auto *display = lv_obj_get_display(editor_);
  int32_t width = lv_display_get_horizontal_resolution(display);
  int32_t bottom = lv_display_get_vertical_resolution(display);
  lv_area_t field;
  lv_obj_get_coords(editor_, &field);
  const int32_t panel_height = spelling_.empty() ? mode_height : candidates_height;
  if (keyboard_ && lv_obj_is_visible(keyboard_)) {
    lv_area_t keyboard;
    lv_obj_get_coords(keyboard_, &keyboard);
    if (keyboard.y1 >= panel_height) bottom = keyboard.y1;
  }
  int32_t y = field.y1 >= panel_height ? field.y1 - panel_height : std::min(field.y2 + 1, bottom - panel_height);
  int32_t panel_width = std::min(width, spelling_.empty() ? mode_width : 680);
  int32_t x = spelling_.empty() ? field.x2 + 1 - panel_width : field.x1;
  lv_obj_set_size(panel_, panel_width, panel_height);
  lv_obj_set_pos(panel_, std::clamp(x, 0, width - panel_width),
                 std::clamp(y, 0, std::max(0, bottom - panel_height)));
}

void PinyinInput::maintain() {
  if (!editor_) return;
  if (!panel_ || !eligible(editor_, keyboard_) || (keyboard_ && lv_keyboard_get_textarea(keyboard_) != editor_)) {
    blur();
    return;
  }
  const bool visible = keyboard_ && lv_obj_is_visible(keyboard_);
  if (keyboard_was_visible_ && !visible && !spelling_.empty()) clear_spelling();
  keyboard_was_visible_ = visible;
  size_t size = lv_display_get_horizontal_resolution(lv_obj_get_display(editor_)) < 480 ? 2 : 3;
  if (!spelling_.empty() && size != page_size_) render();
  else position_panel();
}
} // namespace lilygo::input
