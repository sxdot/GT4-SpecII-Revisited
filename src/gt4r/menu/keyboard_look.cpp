#include "gt4r/menu/keyboard_look.h"

#include <cstdio>
#include <string_view>
#include <utility>

namespace gt4r::menu {

namespace {

constexpr float kLong = 72, kKeyH = 30, kTop = 78, kLeft = 8;
constexpr float kPicture = 181; // the plate's picture's height; its keys (from 76 down) are not used

std::string rect(float x, float y, float w, float h) {
    char out[96];
    std::snprintf(out, sizeof out, "geometry rectangle {%g %g %g %g} ", double(x), double(y), double(w), double(h));
    return out;
}
std::string color_face(const char* name, float x, float y, float w, float h, const char* rgba) {
    return std::string("ColorFace { name string {\"") + name + "\"} " + rect(x, y, w, h) + "color [1] { RGBA {" + rgba + "} } }\n";
}
std::string picture(const std::string& name, const char* path, float x, float y, float w, float h, float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1) {
    std::string out = "ImageFace { name string {\"" + name + "\"} " + rect(x, y, w, h);
    if (u0 != 0 || v0 != 0 || u1 != 1 || v1 != 1) {
        char uv[160];
        std::snprintf(uv, sizeof uv, "texcoord [4] { vector2 {%g %g} vector2 {%g %g} vector2 {%g %g} vector2 {%g %g} } ", double(u0), double(v0), double(u1),
                      double(v0), double(u1), double(v1), double(u0), double(v1));
        out += uv;
    }
    return out + "image_path string {\"" + path + "\"} }\n";
}
// A key's plate: the picture of its kind; a key longer than the disc's long one has that one's ends and its middle drawn out.
std::string plate(const char* name, const KeyboardKey& key, const KeyboardSpot& s, bool chosen, bool number) {
    std::string inside;
    int count = 1;
    if (key.kind == KeyboardKey::Delete) inside = picture("face", chosen ? "image/boot/bsp_OR.png" : "image/boot/bsp.png", 0, 0, s.w, s.h);
    else if (key.kind == KeyboardKey::Done && !number) inside = picture("face", chosen ? "image/boot/enter_OR.png" : "image/boot/enter.png", 0, 0, s.w, s.h);
    else if (s.w <= kKeyboardPitch) inside = picture("face", chosen ? "image/boot/key_OR.png" : "image/boot/key.png", 0, 0, s.w, s.h);
    else {
        const char* path = chosen ? "image/boot/shift_OR.png" : "image/boot/shift.png";
        if (s.w == kLong) inside = picture("face", path, 0, 0, s.w, s.h);
        else {
            constexpr float end = 8, u = end / kLong;
            inside = picture("left", path, 0, 0, end, s.h, 0, 0, u, 1) + picture("face", path, end, 0, s.w - 2 * end, s.h, u, 0, 1 - u, 1) +
                     picture("right", path, s.w - end, 0, end, s.h, 1 - u, 0, 1, 1);
            count = 3;
        }
    }
    return std::string("Composite { name string {\"") + name + "\"} " + rect(0, 0, s.w, s.h) + "children [" + std::to_string(count) + "] {\n" + inside + "} }\n";
}
std::string words(const char* name, const KeyboardKey& key, const KeyboardSpot& s, bool chosen, bool number) {
    const bool enter = key.kind == KeyboardKey::Done && !number, sign = key.kind == KeyboardKey::Char;
    std::string out = std::string("TextFace { name string {\"") + name + "\"} " +
                      (enter ? rect(4, 0, 58, 32) : sign ? rect(0, 0, s.w <= kKeyboardPitch ? 30 : s.w, 30) : rect(4, 0, s.w - 10, 30)) + "text_color RGBA {" + (chosen ? "1 1 1" : "160 160 160") + " 255} adjust_scale digit {1} ";
    if (!sign && !enter) out += "scale_x digit {0.85} scale_y digit {0.85} ";
    return out + "}\n";
}

} // namespace

KeyboardSpot keyboard_spot(const KeyboardKey& key, bool number) {
    using K = KeyboardKey;
    const auto at = [](float x, int row, float w) { return KeyboardSpot{x, kTop + float(row) * kKeyboardPitch, w, kKeyH, row, 1}; };
    if (number) { // 1 2 3 / 4 5 6 / 7 8 9 / Delete 0 Paste / Cancel Done, in the middle of the plate
        const auto cell = [&](int column, int row, int columns = 1) { return at(93 + float(column) * 74, row, float(columns) * 74 - 2); };
        switch (key.kind) {
        case K::Char: return key.c == '0' ? cell(1, 3) : cell((key.c - '1') % 3, (key.c - '1') / 3);
        case K::Delete: return cell(0, 3);
        case K::Paste: return cell(2, 3);
        case K::Cancel: return cell(0, 4);
        default: return cell(1, 4, 2);
        }
    }
    switch (key.kind) {
    case K::Delete: return at(328, 0, kLong);
    case K::Paste: return at(328, 1, kLong);
    case K::Done: return {336, kTop + 2 * kKeyboardPitch, 64, 62, 2, 2};
    case K::Shift: return at(kLeft, 4, kLong - 2); // (the sign after it starts on the letters' pitch)
    case K::Space: return at(144, 4, 182);
    case K::Cancel: return at(328, 4, kLong);
    case K::Char: break;
    }
    if (key.c == '[' || key.c == ']') return at(key.c == '[' ? 80.0f : 112.0f, 4, kKeyboardPitch);
    static constexpr std::pair<std::string_view, float> kRows[] = {{"1234567890", 0}, {"qwertyuiop", 0}, {"asdfghjkl-", 8}, {"zxcvbnm.:_", 24}};
    for (int row = 0; row < 4; ++row)
        if (const size_t i = kRows[row].first.find(key.c); i != std::string_view::npos) return at(kLeft + kRows[row].second + float(i) * kKeyboardPitch, row, kKeyboardPitch);
    return {};
}

std::string keyboard_layout(const std::vector<KeyboardKey>& keys, bool number) {
    std::string faces;
    int count = 0;
    const auto add = [&](const std::string& face) { faces += face, ++count; };
    add(color_face("shadow", 3, 3, kKeyboardW, kKeyboardH, "0 0 0 127"));
    add(color_face("under", 0, 20, kKeyboardW, kKeyboardH - 20, "150 150 155 255"));
    // The plate's own top: the title's bar and the text's box; under it its two greys, for the rows it has not.
    add(picture("top", "image/boot/kboard_bg.png", 0, 0, kKeyboardW, 76, 0, 0, 1, 76 / kPicture));
    add(color_face("body", 0, 76, kKeyboardW, kKeyboardH - 76, "171 171 177 178"));
    add(color_face("tray", 8, 77, 394, kKeyboardH - 77 - 8, "88 86 91 255"));
    add("TextFace { name string {\"name\"} " + rect(0, 1, kKeyboardW, 20) + "text_color RGBA {192 192 192 255} font string {\"hm_16\"} scale_x digit {0.7} scale_y digit {0.7} }\n");
    add("InputTextFace { name string {\"input\"} " + rect(16, 28, 376, 40) + "text_color RGBA {184 132 46 255} font string {\"hb_24\"} align digit {3} adjust_scale digit {1} }\n");
    for (size_t i = 0; i < keys.size(); ++i) {
        const KeyboardSpot s = keyboard_spot(keys[i], number);
        std::string key = "Composite { name string {\"key_" + std::to_string(i) + "\"} " + rect(s.x, s.y, s.w, s.h) + "children [4] {\n";
        key += plate("bg", keys[i], s, false, number) + words("label", keys[i], s, false, number);
        key += plate("bgf", keys[i], s, true, number) + words("labelf", keys[i], s, true, number);
        add(key + "} }\n");
    }
    return std::string("Project { name string {\"BootProject\"} children [1] { RootWindow { name string {\"") + kKeyboardPage +
           "\"} children [1] { Composite { name string {\"Keyboard\"} " + rect(kKeyboardX, kKeyboardY, kKeyboardW, kKeyboardH) + "children [" +
           std::to_string(count) + "] {\n" + faces + "} } } } } }\n";
}

Project keyboard_project(FileReader disc, const std::string& layout, const std::string& language) {
    return Project(
        [disc = std::move(disc), layout](const std::string& path) -> std::optional<Bytes> {
            if (path == "projects/boot/boot.mproject") return Bytes(layout.begin(), layout.end());
            return disc ? disc(path) : std::nullopt;
        },
        "boot", language);
}

} // namespace gt4r::menu
