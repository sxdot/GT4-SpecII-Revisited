#include "gt4r/menu/arcade_online.h"

#include "gt4r/menu/project.h"
#include "gt4r/menu/runtime.h"

namespace gt4r::menu {

namespace {

constexpr const char* kPage = "ArcadeProject::GameRoot";

} // namespace

ArcadeOnlineText arcade_online_text(std::string_view language) {
    // (The square before the help is the disc's own in these four languages.)
    if (language == "US" || language == "GB" || language == "UK")
        return {"Online Battle", "Online Battle: Race against other players over the internet or a local network"};
    if (language == "ES") return {"Batalla en línea", "■ Batalla en línea: compite contra otros jugadores por Internet o a través de una red local."};
    if (language == "FR") return {"Combat en ligne", "■Combat en ligne : mesurez-vous à d'autres joueurs sur Internet ou en réseau local."};
    if (language == "IT") return {"Sfida online", "■ Sfida online: affronta altri piloti su Internet o su una rete locale."};
    if (language == "DE") return {"Online-Kampf", "■Online-Kampf: Treten Sie über das Internet oder ein lokales Netzwerk gegen andere Spieler an."};
    return {};
}

void reword_arcade_online(Project& arcade, const std::string& language) {
    const ArcadeOnlineText t = arcade_online_text(language);
    if (!t.name) return;
    arcade.reword(kPage, "Multi LAN Race", t.name);
    arcade.reword(kPage, "TOOLTIP|LANBattle", t.help);
}

void show_arcade_online(LiveWidget& page) {
    if (page.path() != kPage) return;
    const std::shared_ptr<LiveWidget> button = page.child("LANBattle");
    if (!button || button->insensitive()) return;
    for (const char* name : {"LANBattleBG", "LANBattle"})
        if (const std::shared_ptr<LiveWidget> w = page.child(name)) w->set_property("visible", script::Value::integer(1));
}

} // namespace gt4r::menu
