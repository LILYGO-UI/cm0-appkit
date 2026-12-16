#include <cm0/control.h>
#include "control_capture.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <arpa/inet.h>
#include <fcntl.h>
#include <pwd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
using Clock                  = std::chrono::steady_clock;
constexpr size_t kMaxObjects = 2048, kMaxRequest = 8192, kMaxTree = 384 * 1024;
constexpr size_t kMaxCheckedObjects = 16384;
std::set<lv_obj_t *> protected_objects;
std::set<lv_obj_t *> live_displays;
std::unordered_map<lv_obj_t *, uint64_t> object_ids;
uint64_t next_id = 0;
void forgotten(lv_event_t *event)
{
    auto *obj = lv_event_get_target_obj(event);
    protected_objects.erase(obj);
    live_displays.erase(obj);
    object_ids.erase(obj);
}
uint64_t id_of(lv_obj_t *obj)
{
    auto result = object_ids.emplace(obj, next_id + 1);
    if (result.second) {
        ++next_id;
        lv_obj_add_event_cb(obj, forgotten, LV_EVENT_DELETE, nullptr);
    }
    return result.first->second;
}
std::string quote(const std::string &value)
{
    std::string out = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += char(c);
        } else if (c < 32) {
            char escape[7];
            snprintf(escape, sizeof escape, "\\u%04x", c);
            out += escape;
        } else
            out += char(c);
    }
    return out + '"';
}
std::vector<std::string> fields(const std::string &value)
{
    std::vector<std::string> result;
    std::istringstream stream(value);
    for (std::string word; stream >> word;) result.push_back(word);
    return result;
}
bool number(const std::string &s, int &out)
{
    auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc() && r.ptr == s.data() + s.size();
}
bool decode_text(const std::string &s, std::string &out)
{
    if (s.empty() || s.size() % 2 || s.size() > 2048) return false;
    for (size_t i = 0; i < s.size(); i += 2) {
        unsigned v = 0;
        auto r     = std::from_chars(s.data() + i, s.data() + i + 2, v, 16);
        if (r.ec != std::errc() || r.ptr != s.data() + i + 2 || v < 32 || v == 127) return false;
        out.push_back(char(v));
    }
    // Reject overlong encodings, surrogate code points and truncated input before LVGL decoding.
    for (size_t i = 0; i < out.size();) {
        unsigned b = static_cast<unsigned char>(out[i++]);
        if (b < 128) continue;
        unsigned n = b >= 0xc2 && b <= 0xdf ? 1 : b >= 0xe0 && b <= 0xef ? 2 : b >= 0xf0 && b <= 0xf4 ? 3 : 0;
        if (!n || i + n > out.size()) return false;
        unsigned cp = b & ((1U << (6 - n)) - 1);
        for (unsigned j = 0; j < n; ++j) {
            b = static_cast<unsigned char>(out[i++]);
            if ((b & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (b & 63);
        }
        if ((n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) || (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff ||
            (cp >= 0x80 && cp < 0xa0))
            return false;
    }
    return true;
}
std::string status(const char *s)
{
    return "{\"status\":" + quote(s) + "}";
}
struct Tree {
    std::string json, signature;
    std::unordered_map<std::string, lv_obj_t *> objects;
    const char *error = nullptr;
    size_t count      = 0;
    bool coordinate_only = false;
    void drop_nodes()
    {
        coordinate_only = true;
        json = "[";
        objects.clear();
    }
};
struct Reply {
    std::string meta;
    lilygo_control::Pixels pixels;
};
bool focused(lv_obj_t *obj)
{
    auto *group = lv_obj_get_group(obj);
    return group && lv_group_get_focused(group) == obj && lv_obj_has_state(obj, LV_STATE_FOCUSED);
}
bool enabled(lv_obj_t *obj)
{
    for (; obj; obj = lv_obj_get_parent(obj))
        if (lv_obj_has_state(obj, LV_STATE_DISABLED)) return false;
    return true;
}
std::string name_of(lv_obj_t *obj)
{
#if LV_USE_OBJ_NAME
    const char *s = lv_obj_get_name(obj);
    return s ? s : "";
#else
    (void)obj;
    return {};
#endif
}
bool nonblocking(int fd)
{
    return fcntl(fd, F_SETFD, FD_CLOEXEC) == 0 && fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) == 0;
}
}  // namespace

struct lilygo_ui_control {
    std::string app, last_tree, stamp;
    uint64_t epoch = 1, sequence = 0;
    lilygo_ui_control_hooks hooks{};
    int listener = -1, client = -1;
    uid_t service_uid = 0;
    Clock::time_point expires;
    std::string input, output;
    size_t sent         = 0;
    lv_indev_t *pointer = nullptr;
    lv_indev_data_t sample{};
    struct Gesture {
        bool active = false;
        lv_point_t from{}, to{};
        int duration = 0;
        Clock::time_point start;
    } gesture;

    ~lilygo_ui_control()
    {
        if (client >= 0) close(client);
        if (listener >= 0) close(listener);
        if (pointer) lv_indev_delete(pointer);
    }
    bool available() const
    {
        return lv_display_get_default() && (!hooks.available || hooks.available(hooks.user));
    }
    bool allowed(lv_obj_t *obj) const
    {
        return obj && enabled(obj) && (!hooks.allow_target || hooks.allow_target(hooks.user, obj));
    }
    void invalidate()
    {
        ++epoch;
        stamp.clear();
        last_tree.clear();
    }
    void walk(Tree &tree, lv_obj_t *obj, const std::string &parent, int depth, bool chrome = false, bool live_content = false)
    {
        if (!obj || tree.error || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) || !lv_obj_is_visible(obj)) return;
        if (++tree.count > kMaxCheckedObjects || depth > 64) {
            tree.error = "tree_too_large";
            return;
        }
        // Always finish the privacy and hit-order checks, even without a public tree.
        if (tree.count == kMaxObjects + 1) tree.drop_nodes();
        bool edit = lv_obj_check_type(obj, &lv_textarea_class);
        if (protected_objects.count(obj) || (edit && lv_textarea_get_password_mode(obj))) {
            tree.error = "sensitive_screen";
            return;
        }
        // Unnamed containers can be scrims. Bind the frame to their geometry and hit order too.
        // An app may mark an output-only region (e.g. map tiles) as live. Its root and
        // all input targets retain normal frame checks. New private content is checked above.
        const bool interactive = edit || lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) || lv_obj_get_group(obj);
        const bool passive = live_content && !interactive;
        if (!chrome && !passive) {
            lv_area_t bounds;
            lv_obj_get_coords(obj, &bounds);
            tree.signature += "/" + std::to_string(depth) + ":" + std::to_string(id_of(obj)) + ":" +
                              std::to_string(bounds.x1) + "," + std::to_string(bounds.y1) + "," +
                              std::to_string(bounds.x2) + "," + std::to_string(bounds.y2) + ":" +
                              (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) ? "1" : "0");
        }
        auto name  = name_of(obj);
        bool label = lv_obj_check_type(obj, &lv_label_class), button = lv_obj_check_type(obj, &lv_button_class);
        bool slider = lv_obj_check_type(obj, &lv_slider_class), toggle = lv_obj_check_type(obj, &lv_switch_class);
        const std::string ref  = "n" + std::to_string(id_of(obj));
        std::string parent_ref = parent;
        if (interactive || !name.empty() || label || button || edit || slider || toggle) {
            const char *text = label ? lv_label_get_text(obj) : edit ? lv_textarea_get_text(obj) : "";
            if (text && strnlen(text, 8193) > 8192) {
                tree.drop_nodes();
                if (!passive && (!chrome || interactive))
                    tree.signature += std::to_string(std::hash<std::string_view>{}(text)) + ";";
                text = "";
            }
            lv_area_t b;
            lv_obj_get_coords(obj, &b);
            // Expose the clipped, visible rectangle, even for a partially scrolled widget.
            auto *display = lv_obj_get_display(obj);
            lv_area_t clip{0, 0, lv_display_get_horizontal_resolution(display) - 1,
                           lv_display_get_vertical_resolution(display) - 1};
            for (auto *p = lv_obj_get_parent(obj); p; p = lv_obj_get_parent(p)) {
                if (lv_obj_has_flag(p, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) continue;
                lv_area_t r;
                lv_obj_get_coords(p, &r);
                clip.x1 = std::max(clip.x1, r.x1);
                clip.x2 = std::min(clip.x2, r.x2);
                clip.y1 = std::max(clip.y1, r.y1);
                clip.y2 = std::min(clip.y2, r.y2);
            }
            b.x1 = std::max(b.x1, clip.x1);
            b.x2 = std::min(b.x2, clip.x2);
            b.y1 = std::max(b.y1, clip.y1);
            b.y2 = std::min(b.y2, clip.y2);
            if (b.x1 <= b.x2 && b.y1 <= b.y2) {
                const bool click = lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) && allowed(obj);
                const char *role = edit     ? "textbox"
                                   : button ? "button"
                                   : label  ? "label"
                                   : slider ? "slider"
                                   : toggle ? "switch"
                                            : "container";
                std::string node =
                    "{\"ref\":" + quote(ref) + ",\"parent\":" + quote(parent) + ",\"name\":" + quote(name) +
                    ",\"role\":" + quote(role) + ",\"bounds\":[" + std::to_string(b.x1) + "," + std::to_string(b.y1) +
                    "," + std::to_string(b.x2 - b.x1 + 1) + "," + std::to_string(b.y2 - b.y1 + 1) + "]" +
                    ",\"enabled\":" + (enabled(obj) ? "true" : "false") +
                    ",\"tappable\":" + (click ? "true" : "false") + ",\"focused\":" + (focused(obj) ? "true" : "false");
                if (hooks.target_app)
                    if (auto *app_id = hooks.target_app(hooks.user, obj)) node += ",\"app_id\":" + quote(app_id);
                if (text && *text) node += ",\"text\":" + quote(text);
                node += '}';
                // A clock tick in read-only system chrome does not move an action target.
                if (!passive && (!chrome || click || edit))
                    tree.signature += std::to_string(std::hash<std::string>{}(node)) + ";";
                if (!tree.coordinate_only && tree.json.size() + node.size() + 2 > kMaxTree) tree.drop_nodes();
                if (!tree.coordinate_only) {
                    if (tree.json != "[") tree.json += ',';
                    tree.json += node;
                    tree.objects.emplace(ref, obj);
                    parent_ref = ref;
                }
            }
        }
        const bool system = chrome || name == "cm0_status_bar" || name == "system_status_bar_slot";
        const bool live_children = live_displays.count(obj) || (live_content && !interactive);
        for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i)
            walk(tree, lv_obj_get_child(obj, i), parent_ref, depth + 1, system, live_children);
    }
    Tree read()
    {
        Tree tree;
        tree.json = "[";
        if (!available()) {
            tree.error = "sensitive_screen";
            return tree;
        }
        auto *d      = lv_display_get_default();
        auto *screen = lv_display_get_screen_active(d);
        // LVGL tracks pending layout separately for the active screen and each overlay root.
        for (auto *layer :
             {lv_display_get_layer_bottom(d), screen, lv_display_get_layer_top(d), lv_display_get_layer_sys(d)})
            if (layer) lv_obj_update_layout(layer);
        if (lv_display_get_screen_prev(d)) {
            tree.error = "foreground_transition";
            return tree;
        }
        tree.signature = std::to_string(epoch) + "/" + std::to_string(id_of(screen)) + "/" +
                         std::to_string(lv_display_get_rotation(d)) + "/";
        walk(tree, lv_display_get_layer_bottom(d), "", 0);
        walk(tree, screen, "", 0);
        walk(tree, lv_display_get_layer_top(d), "", 0);
        walk(tree, lv_display_get_layer_sys(d), "", 0);
        tree.json += ']';
        return tree;
    }
    lv_obj_t *hit(int x, int y) const
    {
        lv_point_t p{x, y};
        auto *d = lv_display_get_default();
        for (auto *layer :
             {lv_display_get_layer_sys(d), lv_display_get_layer_top(d), lv_display_get_screen_active(d)}) {
            if (auto *obj = lv_indev_search_obj(layer, &p)) return obj;
        }
        return nullptr;
    }
    static bool intersect(lv_area_t &area, const lv_area_t &bound)
    {
        area.x1 = std::max(area.x1, bound.x1);
        area.y1 = std::max(area.y1, bound.y1);
        area.x2 = std::min(area.x2, bound.x2);
        area.y2 = std::min(area.y2, bound.y2);
        return area.x1 <= area.x2 && area.y1 <= area.y2;
    }
    bool visible_hit(lv_obj_t *object, lv_point_t &center)
    {
        lv_area_t area;
        lv_obj_get_coords(object, &area);
        auto *display = lv_obj_get_display(object);
        lv_area_t clip{0, 0, lv_display_get_horizontal_resolution(display) - 1,
                       lv_display_get_vertical_resolution(display) - 1};
        for (auto *p = lv_obj_get_parent(object); p; p = lv_obj_get_parent(p)) {
            if (lv_obj_has_flag(p, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) continue;
            lv_area_t bound;
            lv_obj_get_coords(p, &bound);
            if (!intersect(clip, bound)) return false;
        }
        if (!intersect(area, clip)) return false;
        center = {(area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2};
        for (auto *p = hit(center.x, center.y); p; p = lv_obj_get_parent(p)) {
            if (p == object) return true;
        }
        return false;
    }
    bool point(int x, int y) const
    {
        auto *d = lv_display_get_default();
        return x >= 0 && y >= 0 && x < lv_display_get_horizontal_resolution(d) &&
               y < lv_display_get_vertical_resolution(d);
    }
    bool inject(lv_point_t p, bool pressed)
    {
        auto *d = lv_display_get_default();
        if (!pointer) {
            pointer = lv_indev_create();
            if (!pointer) return false;
            lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
            lv_indev_set_display(pointer, d);
            lv_indev_set_mode(pointer, LV_INDEV_MODE_EVENT);
            lv_indev_set_user_data(pointer, this);
            lv_indev_set_read_cb(pointer, [](lv_indev_t *dev, lv_indev_data_t *out) {
                *out = static_cast<lilygo_ui_control *>(lv_indev_get_user_data(dev))->sample;
            });
        }
        if (lv_indev_get_display(pointer) != d) lv_indev_set_display(pointer, d);
        const auto rot = lv_display_get_rotation(d);
        const int w = lv_display_get_horizontal_resolution(d), h = lv_display_get_vertical_resolution(d);
        if (rot == LV_DISPLAY_ROTATION_90)
            p = {p.y, w - 1 - p.x};
        else if (rot == LV_DISPLAY_ROTATION_270)
            p = {h - 1 - p.y, p.x};
        else if (rot == LV_DISPLAY_ROTATION_180)
            p = {w - 1 - p.x, h - 1 - p.y};
        sample.point = p;
        sample.state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        lv_indev_read(pointer);
        return true;
    }
    void progress_gesture()
    {
        if (!gesture.active) return;
        auto tree = read();
        if (tree.error) {
            lv_indev_reset(pointer, nullptr);
            gesture.active = false;
            invalidate();
            return;
        }
        auto t = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - gesture.start).count();
        t      = std::min<int64_t>(t, gesture.duration);
        lv_point_t p{int(gesture.from.x + (gesture.to.x - gesture.from.x) * t / gesture.duration),
                     int(gesture.from.y + (gesture.to.y - gesture.from.y) * t / gesture.duration)};
        inject(p, true);
        if (t == gesture.duration) {
            inject(p, false);
            gesture.active = false;
        }
    }
    Reply dispatch(const std::string &line)
    {
        const auto a = fields(line);
        auto error   = [](const char *reason) { return Reply{status(reason), {}}; };
        if (a.empty()) return error("invalid_request");
        if (gesture.active) return error("busy");
        auto tree = read();
        if (tree.error) {
            invalidate();
            return error(tree.error);
        }
        auto *display = lv_display_get_default();
        const int w = lv_display_get_horizontal_resolution(display), h = lv_display_get_vertical_resolution(display);
        if (a.size() == 1 && (a[0] == "OBS" || a[0] == "STATE")) {
            Reply result;
            if (a[0] == "OBS" && !lilygo_control::capture(display, result.pixels)) {
                invalidate();
                return error("capture_unsupported");
            }
            if (a[0] == "OBS") {
                stamp     = std::to_string(epoch) + "-" + std::to_string(++sequence);
                last_tree = tree.signature;
            }
            result.meta = "{\"status\":\"ok\",\"app_id\":" + quote(app) + ",\"pid\":" + std::to_string(getpid()) +
                          ",\"generation\":" + std::to_string(epoch) + ",\"stamp\":" + quote(stamp) +
                          ",\"width\":" + std::to_string(w) + ",\"height\":" + std::to_string(h) +
                          ",\"rotation\":" + std::to_string((4 - int(lv_display_get_rotation(display))) % 4 * 90) +
                          ",\"nodes\":" + tree.json + ",\"source\":" + quote(result.pixels.source) +
                          ",\"pixel_format\":" + quote(result.pixels.format) +
                          ",\"pixel_width\":" + std::to_string(result.pixels.width) +
                          ",\"pixel_height\":" + std::to_string(result.pixels.height) +
                          ",\"pixel_rotation\":" + std::to_string(result.pixels.rotation) + "}";
            return result;
        }
        if (a.size() < 2 || stamp.empty() || a[1] != stamp || last_tree != tree.signature) {
            invalidate();
            return error("stale_observation");
        }
        invalidate();
        if (a[0] == "HOME" && a.size() == 2 && hooks.home)
            return error(hooks.home(hooks.user) ? "dispatched" : "denied");
        if (a[0] == "OPEN" && a.size() == 3 && hooks.open_app)
            return error(hooks.open_app(hooks.user, a[2].c_str()) ? "dispatched" : "denied");
        if (a[0] == "TEXT" && a.size() == 4) {
            auto i = tree.objects.find(a[2]);
            if (i == tree.objects.end()) return error("stale_observation");
            auto *o = i->second;
            if (!allowed(o) || !lv_obj_check_type(o, &lv_textarea_class) || lv_textarea_get_password_mode(o) ||
                !focused(o))
                return error("not_focused");
            lv_point_t center{};
            if (!visible_hit(o, center)) return error("obscured");
            if (a[3] == "BACKSPACE")
                lv_textarea_delete_char(o);
            else {
                std::string value;
                if (!decode_text(a[3], value)) return error("invalid_text");
                lv_textarea_add_text(o, value.c_str());
            }
            return error("dispatched");
        }
        int x, y;
        if (a[0] == "TAP" && (a.size() == 3 || a.size() == 4)) {
            if (a.size() == 3) {
                auto i = tree.objects.find(a[2]);
                if (i == tree.objects.end()) return error("stale_observation");
                lv_point_t center{};
                if (!allowed(i->second) || !visible_hit(i->second, center)) return error("obscured");
                x = center.x;
                y = center.y;
            } else if (!number(a[2], x) || !number(a[3], y))
                return error("invalid_point");
            if (!point(x, y) || !allowed(hit(x, y))) return error("denied");
            if (!inject({x, y}, true)) return error("input_unavailable");
            inject({x, y}, false);
            return error("dispatched");
        }
        int x2, y2, ms;
        if (a[0] == "SWIPE" && a.size() == 7 && number(a[2], x) && number(a[3], y) && number(a[4], x2) &&
            number(a[5], y2) && number(a[6], ms)) {
            if (ms < 40 || ms > 1500 || !point(x, y) || !point(x2, y2)) return error("denied");
            // A system-edge gesture is consumed by the foreground UI; it never clicks the tile beneath it.
            // Generic pointer gestures still require permission at both ends.
            if (hooks.swipe && hooks.swipe(hooks.user, x, y, x2, y2)) return error("dispatched");
            if (!allowed(hit(x, y)) || !allowed(hit(x2, y2))) return error("denied");
            if (!inject({x, y}, true)) return error("input_unavailable");
            gesture = {true, {x, y}, {x2, y2}, ms, Clock::now()};
            return error("dispatched");
        }
        return error("unsupported");
    }
    void close_client()
    {
        if (client >= 0) close(client);
        client = -1;
        input.clear();
        output.clear();
        sent = 0;
    }
    void poll_io()
    {
        progress_gesture();
        if (client < 0) {
            int fd = accept(listener, nullptr, nullptr);
            if (fd < 0) return;
#if defined(__linux__)
            struct ucred peer{};
            socklen_t size = sizeof(peer);
            if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) || peer.uid != service_uid) {
                close(fd);
                return;
            }
#endif
            if (!nonblocking(fd)) {
                close(fd);
                return;
            }
            client  = fd;
            expires = Clock::now() + std::chrono::seconds(3);
        }
        if (Clock::now() > expires) {
            close_client();
            return;
        }
        if (output.empty()) {
            char buf[2048];
            ssize_t n = recv(client, buf, sizeof(buf), 0);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
            if (n <= 0 || input.size() + size_t(n) > kMaxRequest) {
                close_client();
                return;
            }
            input.append(buf, size_t(n));
            auto end = input.find('\n');
            if (end == std::string::npos) return;
            auto reply      = dispatch(input.substr(0, end));
            uint32_t len[2] = {htonl(uint32_t(reply.meta.size())), htonl(uint32_t(reply.pixels.rgb.size()))};
            output.assign(reinterpret_cast<char *>(len), sizeof len);
            output += reply.meta;
            if (!reply.pixels.rgb.empty())
                output.append(reinterpret_cast<const char *>(reply.pixels.rgb.data()), reply.pixels.rgb.size());
        }
        ssize_t n = send(client, output.data() + sent, output.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
        if (n <= 0 || (sent += size_t(n)) == output.size()) close_client();
    }
};
extern "C" void lilygo_ui_control_live_display(lv_obj_t *obj)
{
    if (obj) {
        id_of(obj);
        live_displays.insert(obj);
    }
}
extern "C" void lilygo_ui_control_protect(lv_obj_t *obj)
{
    if (obj) {
        id_of(obj);
        protected_objects.insert(obj);
    }
}
extern "C" lilygo_ui_control *lilygo_ui_control_create(const char *id, const lilygo_ui_control_hooks *hooks)
{
#if defined(__linux__)
    auto *user = getpwnam("lilygo-use");
    if (!user || !id) return nullptr;
    std::unique_ptr<lilygo_ui_control> c(new lilygo_ui_control);
    c->app         = id;
    c->service_uid = user->pw_uid;
    if (hooks) c->hooks = *hooks;
    c->listener = socket(AF_UNIX, SOCK_STREAM, 0);
    if (c->listener < 0 || !nonblocking(c->listener)) return nullptr;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    int n = snprintf(addr.sun_path + 1, sizeof(addr.sun_path) - 1, "lilygo-ui.control.v1.%ld", long(getpid()));
    if (bind(c->listener, reinterpret_cast<sockaddr *>(&addr), offsetof(sockaddr_un, sun_path) + 1 + n) ||
        listen(c->listener, 4))
        return nullptr;
    return c.release();
#else
    (void)id;
    (void)hooks;
    return nullptr;
#endif
}
extern "C" void lilygo_ui_control_poll(lilygo_ui_control *c)
{
    if (c) c->poll_io();
}
extern "C" void lilygo_ui_control_invalidate(lilygo_ui_control *c)
{
    if (c) c->invalidate();
}
extern "C" void lilygo_ui_control_destroy(lilygo_ui_control *c)
{
    delete c;
}

#ifdef CM0_APP_SIMULATOR
#include <cm0/control_simulator.hpp>
#include <iostream>
namespace lilygo_control::simulator {
lilygo_ui_control *create(const char *app_id)
{
    auto *control = new lilygo_ui_control;
    control->app  = app_id;
    return control;
}
Reply request(lilygo_ui_control *control, const std::string &command)
{
    auto reply = control->dispatch(command);
    return {std::move(reply.meta), std::move(reply.pixels.rgb)};
}
void serve(lv_display_t *display, const char *app_id)
{
    std::unique_ptr<lilygo_ui_control> control(create(app_id));
    // This is a simulator test entered explicitly by the local renderer, not a listening endpoint.
    for (std::string command; std::getline(std::cin, command) && command.size() <= kMaxRequest;) {
        lv_tick_inc(30);
        lv_timer_handler();
        lv_refr_now(display);
        auto reply = request(control.get(), command);
        std::cout << reply.metadata.size() << ' ' << reply.rgb.size() << '\n';
        std::cout.write(reply.metadata.data(), reply.metadata.size());
        if (!reply.rgb.empty()) std::cout.write(reinterpret_cast<const char *>(reply.rgb.data()), reply.rgb.size());
        std::cout.flush();
    }
}
}  // namespace lilygo_control::simulator
#endif
