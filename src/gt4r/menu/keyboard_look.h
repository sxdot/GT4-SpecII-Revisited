#pragma once

// The app's on-screen keyboard as the game's name entry (boot's EntryRoot) looks: its plate, keys, fonts and colors, read from the
// player's disc by the names its layout has. The name entry has letters in three rows and signs behind Sym; a session's code or an
// address needs both, so a row of digits stands over the letters, and Space, Paste and Cancel beside them. What the keys do is the
// engine's (app/text_keyboard.h); app/game_keyboard.cpp draws this.

#include "gt4r/menu/project.h"

#include <string>
#include <vector>

namespace gt4r::menu {

struct KeyboardKey {
    enum Kind { Char, Shift, Space, Delete, Paste, Cancel, Done } kind = Char;
    char c = 0; // Char: lower case for a letter
};

// Where a key is on the page's 640 x 480, and its rows for the pad.
struct KeyboardSpot {
    float x = 0, y = 0, w = 0, h = 0;
    int row = 0, rows = 1;
};
inline constexpr float kKeyboardPitch = 32; // a letter's key and the gap after it
inline constexpr int kKeyboardRows = 5;
inline constexpr float kKeyboardX = 116, kKeyboardY = 117, kKeyboardW = 408, kKeyboardH = 246; // the plate

// `number`: the keypad of digits alone.
KeyboardSpot keyboard_spot(const KeyboardKey& key, bool number);

// The page (a project's layout): Keyboard with the title `name`, the text `input` and the keys "key_<index>", each with its
// pictures plain (`bg`) and chosen (`bgf`) and its words in the same two (`label`, `labelf`).
inline constexpr const char* kKeyboardPage = "EntryRoot"; // (the pictures are in this page's pack)
std::string keyboard_layout(const std::vector<KeyboardKey>& keys, bool number);
// The disc's boot project with that layout in place of its own.
Project keyboard_project(FileReader disc, const std::string& layout, const std::string& language);

} // namespace gt4r::menu
