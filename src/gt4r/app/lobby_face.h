#pragma once

// The online lobby's menu pages (menu/lobby_page.h, docs/specs/lobby-pages.md) run over the lobby's screen: a menu runtime of their
// own with the disc's pictures, fonts and sounds, its painter, keys and pointer. The lobby (screen_online_lobby.cpp) gives what they
// show and does what they ask.

#include "gt4r/app/app.h"
#include "gt4r/app/menu_painter.h"
#include "gt4r/menu/lobby_page.h"

#include <functional>
#include <memory>
#include <string>

namespace gt4r {

class LobbyFace {
public:
    // Whether this disc's pages may be tried: its pictures are Spec II's, and it has not failed before ($GT4R_LOBBY_PAGES=0: never).
    static bool wanted(App& app);

    using Act = std::function<void(const std::string& list, int index, const std::string& verb, int arg)>;
    // A picture of the lobby's own in a face of the page's, by the face's name; `at` in the app's units.
    using Picture = std::function<void(const std::string& name, const SDL_FRect& at)>;
    LobbyFace(App& app, const menu::LobbyView& view, Act act, Picture picture);

    // `keys`: the page has the pad, the pointer and the keyboard (false while a text is typed).
    void update(App& app, double dt, menu::LobbyView view, bool keys);
    void render(App& app, Ui& ui);
    // Why the pages cannot go on ("" while they can): the lobby's own drawing takes over.
    const std::string& error() const { return error_; }
    // Its script has left (the view's page "exit").
    bool finished() const { return menus_ && menus_->finished(); }

private:
    void check(App& app);

    menu::LobbyPage page_; // (outlives the menus)
    std::unique_ptr<menu::Runtime> menus_;
    std::unique_ptr<MenuPainter> painter_;
    double time_ = 0;
    std::string error_;
};

} // namespace gt4r
