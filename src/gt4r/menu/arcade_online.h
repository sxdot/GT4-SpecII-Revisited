#pragma once
// Online Battle on Arcade's Mode Selection page: Gran Turismo 4's own place for its Multi-LAN Race (GameRoot's LANBattle, which asks
// for the `network` project and so for the online lobby: game_network.h). Spec II's script hides that button; where the app has
// online races it is shown again, under the name the home screen gives them.

#include <string>

namespace gt4r::menu {

struct LiveWidget;
class Project;

// The button's name and its help line, in English (the disc's own words stay in the other languages).
void reword_arcade_online(Project& arcade, const std::string& language);

// The button and its plate shown: once the page's onInitialize, which hides them, has run. Nothing on any other page.
void show_arcade_online(LiveWidget& page);

} // namespace gt4r::menu
