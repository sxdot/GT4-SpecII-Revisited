#pragma once

// The online lobby as pages of the game's own menus (docs/specs/lobby-pages.md): a menu project of ours (projects/lobby) that a
// menu::Runtime runs with the disc's pictures, fonts and sounds. This is what it needs of the program: the reader that has its files,
// and main::lobby, the object its script reads what to show from and tells what the player did.
//
//   LobbyPage page;                       // before the runtime, and outliving it
//   page.on_act = ...;                    // the player did this
//   menu::Runtime rt(LobbyPage::reader(disc_reader), config);
//   rt.boot(), page.show(view), page.install(rt), rt.start_project(LobbyPage::kProject);
//   page.show(view), rt.update();         // each frame
//
// It knows nothing of lobbies: texts, numbers and lists of rows by name. The script sees a list's serial change with its rows.

#include "gt4r/menu/runtime.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gt4r::menu {

struct LobbyRow {
    std::string label, value, detail, extra, note; // note: its line of help
    std::string image;                      // a picture of the disc's by its path
    bool enabled = true, arrows = false, opens = false, warn = false, mark = false;
    int state = 0;  // the list's own (a player's light)
    int color = -1; // 0xBBGGRR (-1: none)
    std::vector<std::string> choices; // what Cross offers in a list
    int choice = -1;
    bool operator==(const LobbyRow&) const = default;
};
using LobbyRows = std::vector<LobbyRow>;

struct LobbyView {
    std::map<std::string, std::string> text;
    std::map<std::string, int> number;
    std::map<std::string, std::shared_ptr<const LobbyRows>> lists; // (a long list kept by its owner is compared by its address first)
    void list(const std::string& name, LobbyRows rows) { lists[name] = std::make_shared<const LobbyRows>(std::move(rows)); }
};

class LobbyPage {
public:
    static constexpr const char* kProject = "lobby";
    // The disc's files, and the project's (from the folder $GT4R_MENU_PROJECTS when it has them: a script tried without a build).
    static FileReader reader(FileReader disc);
    // main::lobby, after boot().
    void install(Runtime& rt);
    void show(LobbyView view);
    const LobbyView& view() const { return view_; }

    // `verb`: press, step (arg -1 / 1), choose (arg: the choice), other, focus of row `index` of `list`; or, with no list, a word of
    // the page's own (back, answer ...).
    std::function<void(const std::string& list, int index, const std::string& verb, int arg)> on_act;
    // The pages cannot be shown ("" while they can).
    const std::string& failure() const { return failure_; }

    static std::string plain(std::string text); // as the menus' texts have it: '%' begins their markup

private:
    const LobbyRow* row(const std::string& list, int i) const;

    LobbyView view_;
    std::map<std::string, int> serials_;
    int serial_ = 0;
    std::string failure_;
};

} // namespace gt4r::menu
