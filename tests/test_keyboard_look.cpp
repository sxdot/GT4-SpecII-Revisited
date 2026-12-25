// The app's on-screen keyboard as the game's name entry (menu/keyboard_look.h): where its keys are, and its page. How it looks is
// checked with a disc.

#include "test_framework.h"

#include "gt4r/menu/keyboard_look.h"
#include "gt4r/menu/runtime.h"

#include <string>
#include <vector>

using namespace gt4r;
using menu::KeyboardKey;
using menu::KeyboardSpot;

namespace {

std::vector<KeyboardKey> keys(bool number) {
    std::vector<KeyboardKey> out;
    for (const char c : std::string(number ? "1234567890" : "1234567890qwertyuiopasdfghjkl-zxcvbnm.:_[]")) out.push_back({KeyboardKey::Char, c});
    if (!number) out.push_back({KeyboardKey::Shift, 0}), out.push_back({KeyboardKey::Space, 0});
    for (const auto k : {KeyboardKey::Delete, KeyboardKey::Paste, KeyboardKey::Cancel, KeyboardKey::Done}) out.push_back({k, 0});
    return out;
}

} // namespace

TEST(keyboard_look_places_every_key) {
    for (const bool number : {false, true}) {
        const std::vector<KeyboardKey> all = keys(number);
        for (size_t i = 0; i < all.size(); ++i) {
            const KeyboardSpot a = menu::keyboard_spot(all[i], number);
            CHECK(a.w > 0 && a.x >= 8 && a.x + a.w <= 402 && a.y >= 77 && a.y + a.h <= menu::kKeyboardH - 6);
            CHECK(a.row >= 0 && a.row + a.rows <= menu::kKeyboardRows);
            for (size_t j = i + 1; j < all.size(); ++j) {
                const KeyboardSpot b = menu::keyboard_spot(all[j], number);
                const bool over = a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
                // (Enter's picture is narrower at its foot, beside the last letter's key.)
                CHECK(!over || (all[i].c == '_' && all[j].kind == KeyboardKey::Done));
            }
        }
    }
}

TEST(keyboard_look_builds_its_page) {
    for (const bool number : {false, true}) {
        const std::vector<KeyboardKey> all = keys(number);
        const auto project = menu::LiveWidget::build(menu::parse_layout(std::string_view(menu::keyboard_layout(all, number))), nullptr);
        const auto page = project->child(menu::kKeyboardPage);
        CHECK(page && page->child("Keyboard"));
        if (!page || !page->child("Keyboard")) continue;
        const auto board = page->child("Keyboard");
        CHECK(board->child("name") && board->child("input"));
        for (size_t i = 0; i < all.size(); ++i) {
            const auto key = board->child("key_" + std::to_string(i));
            CHECK(key && key->child("bg") && key->child("bgf") && key->child("label") && key->child("labelf"));
        }
        CHECK(board->child("top")->data.find("texcoord")->items.size() == 4);
    }
}
