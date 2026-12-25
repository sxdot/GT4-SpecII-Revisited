#include "gt4r/menu/dialog_page.h"

#include "gt4r/menu/lobby_page.h"
#include "gt4r/menu/native.h"
#include "gt4r/save/host_files.h"

#include <cstdlib>
#include <string_view>
#include <utility>

namespace gt4r::menu_projects { // (CMakeLists.txt embeds them)
extern const unsigned char kDialogLayout[];
extern const std::size_t kDialogLayout_size;
extern const unsigned char kDialogScript[];
extern const std::size_t kDialogScript_size;
} // namespace gt4r::menu_projects

namespace gt4r::menu {

using script::Args;
using script::Value;
using script::Vm;

FileReader DialogPage::reader(FileReader disc) {
    return [disc = std::move(disc)](const std::string& path) -> std::optional<Bytes> {
        namespace files = menu_projects;
        const std::string_view name = !path.empty() && path[0] == '/' ? std::string_view(path).substr(1) : std::string_view(path);
        const bool layout = name == "projects/dialog/dialog.mproject", code = name == "projects/dialog/dialog.adc";
        if (layout || code) {
            if (const char* folder = std::getenv("GT4R_MENU_PROJECTS"); folder && *folder)
                if (const std::optional<std::string> t = host::read_text(std::string(folder) + "/" + std::string(name.substr(9)))) return Bytes(t->begin(), t->end());
            if (layout) return Bytes(files::kDialogLayout, files::kDialogLayout + files::kDialogLayout_size);
            return Bytes(files::kDialogScript, files::kDialogScript + files::kDialogScript_size);
        }
        return disc ? disc(path) : std::nullopt;
    };
}

int DialogPage::kind(const DialogText& t) {
    if (t.no.empty()) return t.warning ? 2 : 0;
    return t.yes_first ? 1 : 3;
}

void DialogPage::install(Runtime& rt) {
    auto ask = std::make_shared<Object>("Ask");
    const auto text = [&](const char* name, const std::string& s) {
        ask->method(name, [shown = LobbyPage::plain(s)](Vm&, const Value&, Args) { return Value::string(shown); });
    };
    text("title", text_.title), text("message", text_.message), text("yes", text_.yes), text("no", text_.no), text("other", text_.other);
    ask->method("kind", [this](Vm&, const Value&, Args) { return Value::integer(kind(text_)); });
    ask->method("hasOther", [this](Vm&, const Value&, Args) { return Value::integer(!text_.no.empty() && !text_.other.empty()); });
    ask->method("answer", [this](Vm&, const Value&, Args a) {
        answer = arg_int(a, 0);
        return Value{};
    });
    ask->method("fail", [this](Vm&, const Value&, Args a) {
        failure = arg_text(a, 0, "the dialog could not open");
        return Value{};
    });
    rt.vm().root()->define("ask", object_value(ask));
}

} // namespace gt4r::menu
