#pragma once

// Ours: the pause menu's "Suspend & Exit" row. The disc's pause movie (menu/common/pause.strb) read into memory gets one
// more row under the last of its menus, made of the movie's own EXIT row (its plate, light, sounds and press animation);
// nothing of the disc's is changed or kept. docs/formats/suspend.md.

#include "gt4r/race/strobe.h"

#include <string>

namespace gt4r::race {

// The row's result: EXIT_MENU("suspend").
inline constexpr const char* kPauseSuspend = "suspend";

// Adds the row, with `words` on it, to the menus with a Screen Settings row (MENU_NORMAL, MENU_RETRY), and makes their
// panel a row taller. False, and the movie as it was, when it is not laid out as the discs' pause movie.
bool add_suspend_row(StrobeMovie& pause, const std::string& words);

} // namespace gt4r::race
