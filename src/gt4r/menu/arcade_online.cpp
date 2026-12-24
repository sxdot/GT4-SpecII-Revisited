#include "gt4r/menu/arcade_online.h"

#include "gt4r/menu/project.h"
#include "gt4r/menu/runtime.h"

namespace gt4r::menu {

namespace {

constexpr const char* kPage = "ArcadeProject::GameRoot";

} // namespace

void reword_arcade_online(Project& arcade, const std::string& language) {
    if (language != "US" && language != "GB" && language != "UK") return;
    arcade.reword(kPage, "Multi LAN Race", "Online Battle");
    arcade.reword(kPage, "TOOLTIP|LANBattle", "Online Battle: Race against other players over the internet or a local network");
}

void show_arcade_online(LiveWidget& page) {
    if (page.path() != kPage) return;
    const std::shared_ptr<LiveWidget> button = page.child("LANBattle");
    if (!button || button->insensitive()) return;
    for (const char* name : {"LANBattleBG", "LANBattle"})
        if (const std::shared_ptr<LiveWidget> w = page.child(name)) w->set_property("visible", script::Value::integer(1));
}

} // namespace gt4r::menu
