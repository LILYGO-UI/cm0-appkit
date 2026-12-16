// Exercise the production LVGL dispatcher without opening a device socket.
#include "../src/control.cpp"
#include <cassert>
#include <vector>

int main()
{
    lv_init();
    auto *display = lv_display_create(320, 480);
    std::vector<uint8_t> buffer(320 * 16 * 4);
    lv_display_set_buffers(display, buffer.data(), nullptr, buffer.size(), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display, [](lv_display_t *d, const lv_area_t *, uint8_t *) { lv_display_flush_ready(d); });
    {
        lilygo_ui_control ctl;
        ctl.app      = "cc.lilygo.ui.ControlTest";
        auto *screen = lv_screen_active();
        auto *button = lv_button_create(screen);
        lv_obj_set_size(button, 65, 50);
        lv_obj_set_pos(button, 28, 35);
        int clicks = 0;
        lv_obj_add_event_cb(
            button, [](lv_event_t *e) { ++*static_cast<int *>(lv_event_get_user_data(e)); }, LV_EVENT_CLICKED, &clicks);
        auto observe = [&]() {
            lv_tick_inc(25);
            lv_refr_now(display);
            auto r = ctl.dispatch("OBS");
            assert(r.meta.find("\"status\":\"ok\"") != std::string::npos && !r.pixels.rgb.empty());
            return ctl.stamp;
        };
        const std::string button_ref = "n" + std::to_string(id_of(button));
        int previous                 = 0;
        for (auto rot : {LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_90, LV_DISPLAY_ROTATION_270}) {
            lv_display_set_rotation(display, rot);
            auto first = observe();
            assert(ctl.dispatch("TAP " + first + " " + button_ref).meta == status("dispatched"));
            assert(clicks == ++previous);
            assert(ctl.dispatch("TAP " + first + " " + button_ref).meta == status("stale_observation"));
        }
        lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
        ctl.hooks.allow_target = [](void *, lv_obj_t *) { return false; };
        ctl.hooks.swipe = [](void *, int, int y, int, int end_y) { return y < 10 && end_y - y > 64; };
        assert(ctl.dispatch("SWIPE " + observe() + " 50 5 50 210 350").meta == status("dispatched"));
        assert(ctl.dispatch("SWIPE " + observe() + " 50 90 50 210 350").meta == status("denied"));
        assert(clicks == previous);
        ctl.hooks = {};
        auto *field = lv_textarea_create(screen);
        lv_obj_set_pos(field, 10, 140);
        auto *group = lv_group_create();
        lv_group_add_obj(group, field);
        lv_group_add_obj(group, button);
        lv_group_focus_obj(field);
        const std::string edit_ref = " n" + std::to_string(id_of(field)) + " ";
        assert(ctl.dispatch("TEXT " + observe() + edit_ref + "41e4b8ad").meta == status("dispatched"));
        assert(std::string(lv_textarea_get_text(field)) == "A中");
        assert(ctl.dispatch("TEXT " + observe() + edit_ref + "BACKSPACE").meta == status("dispatched"));
        assert(std::string(lv_textarea_get_text(field)) == "A");
        // Live pixels under a stationary editor must not starve input. A new interactive
        // object in the same subtree still invalidates the previous observation.
        auto *tiles = lv_obj_create(screen);
        lv_obj_set_pos(tiles, 10, 330);
        lv_obj_set_size(tiles, 180, 70);
        lilygo_ui_control_live_display(tiles);
        auto live_frame = observe();
        auto *tile = lv_label_create(tiles);
        lv_label_set_text(tile, "updated tile");
        assert(ctl.dispatch("TEXT " + live_frame + edit_ref + "42").meta == status("dispatched"));
        assert(std::string(lv_textarea_get_text(field)) == "AB");
        live_frame = observe();
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        assert(ctl.dispatch("TEXT " + live_frame + edit_ref + "43").meta == status("stale_observation"));
        lv_obj_delete(tiles);
        auto stale = observe();
        lv_group_focus_obj(button);
        assert(ctl.dispatch("TEXT " + stale + edit_ref + "42").meta == status("stale_observation"));
        assert(ctl.dispatch("TEXT " + observe() + edit_ref + "42").meta == status("not_focused"));
        auto before_modal = observe();
        auto cover        = lv_obj_create(lv_layer_top());
        lv_obj_set_pos(cover, 10, 15);
        lv_obj_set_size(cover, 120, 105);
        assert(ctl.dispatch("TAP " + before_modal + " " + button_ref).meta == status("stale_observation"));
        assert(ctl.dispatch("TAP " + observe() + " " + button_ref).meta == status("obscured"));
        lilygo_ui_control_protect(cover);
        auto hidden = ctl.dispatch("OBS");
        assert(hidden.meta == status("sensitive_screen") && hidden.pixels.rgb.empty());
        lv_obj_delete(cover);
        lv_textarea_set_password_mode(field, true);
        hidden = ctl.dispatch("OBS");
        assert(hidden.meta == status("sensitive_screen") && hidden.pixels.rgb.empty());
        assert(ctl.dispatch("TAP " + stale + " " + button_ref).meta == status("sensitive_screen"));
        assert(clicks == previous);
        lv_textarea_set_password_mode(field, false);
        auto *long_text = lv_label_create(screen);
        lv_obj_set_pos(long_text, 0, 300);
        lv_obj_set_size(long_text, 150, 30);
        lv_label_set_text(long_text, std::string(8200, 'a').c_str());
        auto coordinate = ctl.dispatch("OBS");
        assert(coordinate.meta.find("\"nodes\":[]") != std::string::npos && !coordinate.pixels.rgb.empty());
        auto old = ctl.stamp;
        lv_label_set_text(long_text, std::string(8200, 'b').c_str());
        assert(ctl.dispatch("TAP " + old + " 48 55").meta == status("stale_observation"));
        assert(ctl.dispatch("TAP " + observe() + " 48 55").meta == status("dispatched"));
        assert(clicks == ++previous);
        auto *secret = lv_textarea_create(lv_layer_top());
        lv_textarea_set_password_mode(secret, true);
        hidden = ctl.dispatch("OBS");
        assert(hidden.meta == status("sensitive_screen") && hidden.pixels.rgb.empty());
        lv_obj_delete(secret);
        lv_obj_delete(long_text);
        lv_group_delete(group);
    }
    lv_display_delete(display);
    lv_deinit();
}
