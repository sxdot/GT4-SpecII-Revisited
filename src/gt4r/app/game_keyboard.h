#pragma once

// The game's own keyboard (menu/keyboard_look.h) wherever the app opens one on the screen: the look of every gt3r::TextKeyboard.
// Where a disc has not its pictures, or $GT4R_GAME_KEYBOARD=0, the engine's own is drawn.

namespace gt4r {

class App;

void start_game_keyboard(App& app);
void end_game_keyboard(); // before the renderer goes

} // namespace gt4r
