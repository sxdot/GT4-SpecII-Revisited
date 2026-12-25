#pragma once

// The game's own dialog box over any screen, for the app's questions and notices (menu/dialog_page.h): a menu runtime of its own with
// the disc's pictures, fonts and sounds. PageQuestion (app/page.h) asks with it and draws a box of ours where it cannot run.

#include "gt4r/app/app.h"
#include "gt4r/app/menu_painter.h"
#include "gt4r/menu/dialog_page.h"

#include <memory>
#include <optional>

namespace gt4r {

class GameDialog {
public:
    // The box opened; null where this disc's cannot be (no disc, not Spec II's, one that failed before; $GT4R_GAME_DIALOG=0: never).
    static std::unique_ptr<GameDialog> open(App& app, const menu::DialogText& text);

    // Its keys, pointer and pictures. False: it cannot go on (no answer will come).
    bool update(App& app, double dt);
    void render(Ui& ui);
    std::optional<int> answer() const { return page_.answer; } // menu::DialogPage::kYes ..., once closed

private:
    explicit GameDialog(const menu::DialogText& text) : page_(text) {}
    bool failed(App& app, std::string why = {});

    menu::DialogPage page_; // (outlives the menus)
    std::unique_ptr<menu::Runtime> menus_;
    std::unique_ptr<MenuPainter> painter_;
    double time_ = 0;
};

} // namespace gt4r
