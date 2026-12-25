#include "gt4r/race/pause_suspend.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string_view>

namespace gt4r::race {

namespace {

using Movie = StrobeMovie;

constexpr size_t kRowLetters = 16; // what the row's plate holds at the size of the disc's words
constexpr int kMaxDepth = 6; // (sprites in sprites: a file that names itself ends here)

bool holds_text(const Movie& m, size_t sprite, const std::string& words, int depth = 0) {
    if (sprite >= m.sprites.size() || depth > kMaxDepth) return false;
    for (const Movie::Track& t : m.sprites[sprite].tracks) {
        if (t.kind == Movie::kText && t.index < m.texts.size() && m.texts[t.index].text == words) return true;
        if (t.kind == Movie::kSprite && holds_text(m, t.index, words, depth + 1)) return true;
        if (t.kind == Movie::kButton && t.index < m.buttons.size())
            for (const u16 state : m.buttons[t.index].states)
                if (holds_text(m, state, words, depth + 1)) return true;
    }
    return false;
}

// AVM1: EXIT_MENU("suspend"); stop().
Bytes suspend_script() {
    Bytes push{0x00};
    auto chars = [&push](std::string_view s) {
        for (const char c : s) push.push_back(u8(c));
        push.push_back(0);
    };
    chars(kPauseSuspend);
    for (const u8 b : {0x07, 0x01, 0x00, 0x00, 0x00, 0x00}) push.push_back(b); // one argument; the name's string follows
    chars("EXIT_MENU");
    Bytes out{0x96, u8(push.size()), 0x00};
    out.insert(out.end(), push.begin(), push.end());
    for (const u8 b : {0x3D, 0x17, 0x07, 0x00}) out.push_back(b); // CallFunction, Pop, Stop, End
    return out;
}

// The EXIT row's sprites and buttons again, with other words.
struct Copier {
    Movie& m;
    const std::string& words;
    std::map<u16, u16> sprites, buttons;

    // A font of the movie's narrower: its name has the size, "hm_16#1*80,80" in percent across and down.
    int narrower(int from, float by) {
        const std::string name = size_t(from) < m.fonts.size() ? m.fonts[size_t(from)] : std::string("hm_16");
        const size_t star = name.find('*');
        float x = 100, y = 100;
        if (star != std::string::npos) {
            x = y = float(std::atof(name.c_str() + star + 1));
            if (const size_t comma = name.find(',', star); comma != std::string::npos) y = float(std::atof(name.c_str() + comma + 1));
        }
        char size[32];
        std::snprintf(size, sizeof size, "*%.0f,%.0f", double(x * by), double(y));
        m.fonts.push_back(name.substr(0, star) + size);
        return int(m.fonts.size() - 1);
    }
    u16 sprite(u16 from, int depth = 0) {
        if (from >= m.sprites.size() || depth > kMaxDepth || !holds_text(m, from, "EXIT")) return from; // (shared: the light, the plate)
        if (const auto it = sprites.find(from); it != sprites.end()) return it->second;
        Movie::Sprite s = m.sprites[from];
        for (Movie::Track& t : s.tracks) {
            if (t.kind == Movie::kText && t.index < m.texts.size() && m.texts[t.index].text == "EXIT") {
                Movie::TextField text = m.texts[t.index];
                text.text = words;
                if (words.size() > kRowLetters) text.font = narrower(text.font, float(kRowLetters) / float(words.size()));
                m.texts.push_back(std::move(text));
                t.index = u16(m.texts.size() - 1);
            } else if (t.kind == Movie::kSprite) {
                t.index = sprite(t.index, depth + 1);
            } else if (t.kind == Movie::kButton && t.index < m.buttons.size()) {
                t.index = button(t.index, depth + 1);
            }
        }
        m.sprites.push_back(std::move(s));
        return sprites[from] = u16(m.sprites.size() - 1);
    }
    u16 button(u16 from, int depth) {
        if (const auto it = buttons.find(from); it != buttons.end()) return it->second;
        Movie::Button b = m.buttons[from];
        for (u16& state : b.states) state = sprite(state, depth + 1);
        m.buttons.push_back(std::move(b));
        return buttons[from] = u16(m.buttons.size() - 1);
    }
};

struct Menu {
    int first = 0, end = 0;                 // the state's frames
    size_t exit = 0, last = 0, panel = 0;   // root tracks: the EXIT row, the lowest row, the panel's body
    float step = 0, bottom = 0;             // a row's height; the panel's bottom on the canvas
};

bool find_menu(const Movie& m, const char* label, Menu& out) {
    const Movie::Sprite& root = m.sprites[0];
    out.first = root.label(label);
    if (out.first < 0) return false;
    bool exit = false, panel = false;
    std::vector<float> rows;
    float lowest = -1e30f, tallest = 0;
    for (size_t i = 0; i < root.tracks.size(); ++i) {
        const Movie::Track& t = root.tracks[i];
        if (t.keys.empty()) continue;
        if (t.kind == Movie::kSprite && t.first == out.first + 1) { // (the rows come a frame after their panel)
            const float y = t.keys.back().y;
            rows.push_back(y);
            if (y > lowest) lowest = y, out.last = i;
            if (holds_text(m, t.index, "EXIT")) exit = true, out.exit = i;
        } else if (t.kind != Movie::kText && t.kind != Movie::kSprite && t.kind != Movie::kButton && t.first == out.first && t.index < m.shapes.size()) {
            const Movie::Shape& shape = m.shapes[t.index];
            if (shape.y1 - shape.y0 <= tallest) continue; // (the title's bar and the corners start with it)
            tallest = shape.y1 - shape.y0;
            panel = true, out.panel = i, out.end = t.end;
            out.bottom = t.keys.back().y + shape.y1;
        }
    }
    if (!exit || !panel || rows.size() < 2) return false;
    std::sort(rows.begin(), rows.end());
    out.step = rows[rows.size() - 1] - rows[rows.size() - 2];
    return out.step > 1 && out.end > out.first;
}

} // namespace

bool add_suspend_row(StrobeMovie& pause, const std::string& words) {
    if (pause.sprites.empty()) return false;
    std::vector<Menu> menus;
    for (const char* label : {"MENU_NORMAL", "MENU_RETRY"}) {
        Menu menu;
        if (!find_menu(pause, label, menu)) return false;
        menus.push_back(menu);
    }
    const u16 exit_sprite = pause.sprites[0].tracks[menus[0].exit].index;
    for (const Menu& menu : menus)
        if (pause.sprites[0].tracks[menu.exit].index != exit_sprite) return false;

    Copier copy{pause, words, {}, {}};
    const u16 row = copy.sprite(exit_sprite);
    pause.actions.push_back(suspend_script());
    Movie::Sprite& s = pause.sprites[row];
    if (s.frame_actions.empty()) return false;
    const auto chosen = std::max_element(s.frame_actions.begin(), s.frame_actions.end()); // (the animation's last frame does the row's work)
    chosen->second = int(pause.actions.size() - 1);

    std::vector<Movie::Track>& tracks = pause.sprites[0].tracks;
    std::vector<Movie::Track> rows;
    for (const Menu& menu : menus) {
        // The panel, a row taller.
        Movie::Shape body = pause.shapes[tracks[menu.panel].index];
        const float middle = (body.y0 + body.y1) / 2;
        for (Movie::Shape::Group& g : body.groups)
            for (Movie::Point& p : g.triangles)
                if (p.y > middle) p.y += menu.step; // (its foot, with the notches of its corners)
        body.y1 += menu.step;
        pause.shapes.push_back(std::move(body));
        tracks[menu.panel].index = u16(pause.shapes.size() - 1);
        // Its bottom corners, objects that stay through every state: down with it in this one's frames.
        for (Movie::Track& t : tracks) {
            if (t.first > menu.first || t.end < menu.end || t.keys.empty() || &t == &tracks[menu.panel]) continue;
            if (t.kind == Movie::kText || t.kind == Movie::kSprite || t.kind == Movie::kButton) continue;
            if (t.index >= pause.shapes.size() || std::fabs(t.key_at(menu.end - 1).y + pause.shapes[t.index].y1 - menu.bottom) > 0.5f) continue;
            while (int(t.keys.size()) < menu.end - t.first + 1) t.keys.push_back(Movie::Key(t.keys.back()));
            for (int f = menu.first; f < menu.end; ++f) t.keys[size_t(f - t.first)].y += menu.step;
        }
        // The row under the last one, coming and going as it does.
        Movie::Track t = tracks[menu.last];
        t.index = row, t.name.clear();
        for (Movie::Key& k : t.keys) k.y += menu.step;
        rows.push_back(std::move(t));
    }
    u32 depth = 0;
    for (const Movie::Track& t : tracks) depth = std::max(depth, t.depth);
    for (Movie::Track& t : rows) t.depth = ++depth, tracks.push_back(std::move(t));
    return true;
}

} // namespace gt4r::race
