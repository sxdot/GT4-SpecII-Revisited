#pragma once

// A question or a notice of the app's own in the game's dialog box (the disc's common project's ConfirmDialog): our menu project
// (menu/projects/dialog) opens it over an empty page and tells the answer. app/game_dialog.h runs it over a screen.

#include "gt4r/menu/runtime.h"

#include <optional>
#include <string>

namespace gt4r::menu {

struct DialogText {
    std::string title, message;
    std::string yes = "OK";
    std::string no;     // "": a notice, `yes` its only button
    std::string other;  // a third button between them ("": none)
    bool yes_first = false; // the focus starts on `yes`, else on `no`
    bool warning = false;   // a notice with the game's yellow bar and warning sign (it has no title)
};

class DialogPage {
public:
    static constexpr const char* kProject = "dialog";
    static constexpr int kNo = 0, kYes = 1, kOther = 2;

    // The disc's files with our project beside them ($GT4R_MENU_PROJECTS: a folder tried in its place, as the lobby's).
    static FileReader reader(FileReader disc);
    // The dialog's kind (ConfirmDialog.open's second argument): 0 a notice, 1 a question on Yes, 2 a warning, 3 a question on No.
    static int kind(const DialogText& t);

    explicit DialogPage(DialogText text) : text_(std::move(text)) {}
    DialogPage(const DialogPage&) = delete;
    DialogPage& operator=(const DialogPage&) = delete;
    void install(Runtime& rt); // main::ask (this outlives the runtime)

    std::optional<int> answer; // once the box has closed
    std::string failure;       // why the script cannot ask

private:
    DialogText text_;
};

} // namespace gt4r::menu
