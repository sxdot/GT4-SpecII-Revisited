#include "gt4r/menu/lobby_page.h"

#include "gt4r/menu/native.h"
#include "gt4r/save/host_files.h"

#include <cstdlib>
#include <string_view>
#include <utility>

namespace gt4r::menu_projects { // (CMakeLists.txt embeds them)
extern const unsigned char kLobbyLayout[];
extern const std::size_t kLobbyLayout_size;
extern const unsigned char kLobbyScript[];
extern const std::size_t kLobbyScript_size;
} // namespace gt4r::menu_projects

namespace gt4r::menu {

using script::Args;
using script::Value;
using script::Vm;

FileReader LobbyPage::reader(FileReader disc) {
    return [disc = std::move(disc)](const std::string& path) -> std::optional<Bytes> {
        namespace files = menu_projects;
        const std::string_view name = !path.empty() && path[0] == '/' ? std::string_view(path).substr(1) : std::string_view(path);
        const bool layout = name == "projects/lobby/lobby.mproject", code = name == "projects/lobby/lobby.adc";
        if (layout || code) {
            if (const char* folder = std::getenv("GT4R_MENU_PROJECTS"); folder && *folder)
                if (const std::optional<std::string> t = host::read_text(std::string(folder) + "/" + std::string(name.substr(9)))) return Bytes(t->begin(), t->end());
            if (layout) return Bytes(files::kLobbyLayout, files::kLobbyLayout + files::kLobbyLayout_size);
            return Bytes(files::kLobbyScript, files::kLobbyScript + files::kLobbyScript_size);
        }
        return disc ? disc(path) : std::nullopt;
    };
}

std::string LobbyPage::plain(std::string text) {
    for (size_t i = 0; (i = text.find('%', i)) != std::string::npos; i += 2) text.insert(i, 1, '%');
    return text;
}

void LobbyPage::show(LobbyView view) {
    bool changed = view.text != view_.text || view.number != view_.number;
    const auto same = [](const std::shared_ptr<const LobbyRows>& a, const std::shared_ptr<const LobbyRows>& b) { return a == b || (a && b && *a == *b); };
    for (const auto& [name, rows] : view.lists)
        if (const auto it = view_.lists.find(name); it == view_.lists.end() || !same(it->second, rows)) ++serials_[name], changed = true;
    for (const auto& [name, rows] : view_.lists)
        if (!view.lists.count(name)) ++serials_[name], changed = true;
    view_ = std::move(view);
    if (changed) ++serial_;
}

const LobbyRow* LobbyPage::row(const std::string& list, int i) const {
    const auto it = view_.lists.find(list);
    return it != view_.lists.end() && it->second && i >= 0 && size_t(i) < it->second->size() ? &(*it->second)[size_t(i)] : nullptr;
}

void LobbyPage::install(Runtime& rt) {
    auto lobby = std::make_shared<Object>("Lobby");
    lobby->property("serial", [this] { return Value::integer(serial_); });
    lobby->method("text", [this](Vm&, const Value&, Args a) {
        const auto it = view_.text.find(arg_text(a, 0));
        return Value::string(it == view_.text.end() ? std::string() : plain(it->second));
    });
    // (a word the script compares: the page's name, a picture's path)
    lobby->method("word", [this](Vm&, const Value&, Args a) {
        const auto it = view_.text.find(arg_text(a, 0));
        return Value::string(it == view_.text.end() ? std::string() : it->second);
    });
    lobby->method("number", [this](Vm&, const Value&, Args a) {
        const auto it = view_.number.find(arg_text(a, 0));
        return Value::integer(it == view_.number.end() ? 0 : it->second);
    });
    lobby->method("listSerial", [this](Vm&, const Value&, Args a) {
        const auto it = serials_.find(arg_text(a, 0));
        return Value::integer(it == serials_.end() ? 0 : it->second);
    });
    lobby->method("count", [this](Vm&, const Value&, Args a) {
        const auto it = view_.lists.find(arg_text(a, 0));
        return Value::integer(it == view_.lists.end() || !it->second ? 0 : s32(it->second->size()));
    });
    const auto text = [&](const char* name, std::function<std::string(const LobbyRow&)> of) {
        lobby->method(name, [this, of](Vm&, const Value&, Args a) {
            const LobbyRow* r = row(arg_text(a, 0), arg_int(a, 1, -1));
            return Value::string(r ? of(*r) : std::string());
        });
    };
    text("getLabel", [](const LobbyRow& r) { return plain(r.label); });
    text("getValue", [](const LobbyRow& r) { return plain(r.value); });
    text("getDetail", [](const LobbyRow& r) { return plain(r.detail); });
    text("getExtra", [](const LobbyRow& r) { return plain(r.extra); });
    text("getNote", [](const LobbyRow& r) { return plain(r.note); });
    text("getImage", [](const LobbyRow& r) { return r.image; });
    const auto number = [&](const char* name, std::function<int(const LobbyRow&)> of) {
        lobby->method(name, [this, of](Vm&, const Value&, Args a) {
            const LobbyRow* r = row(arg_text(a, 0), arg_int(a, 1, -1));
            return Value::integer(r ? of(*r) : 0);
        });
    };
    number("isEnabled", [](const LobbyRow& r) { return int(r.enabled); });
    number("hasArrows", [](const LobbyRow& r) { return int(r.arrows); });
    number("opens", [](const LobbyRow& r) { return int(r.opens); });
    number("warns", [](const LobbyRow& r) { return int(r.warn); });
    number("isMarked", [](const LobbyRow& r) { return int(r.mark); });
    number("getState", [](const LobbyRow& r) { return r.state; });
    number("hasColor", [](const LobbyRow& r) { return int(r.color >= 0); });
    number("getRed", [](const LobbyRow& r) { return r.color & 255; });
    number("getGreen", [](const LobbyRow& r) { return (r.color >> 8) & 255; });
    number("getBlue", [](const LobbyRow& r) { return (r.color >> 16) & 255; });
    number("choiceCount", [](const LobbyRow& r) { return int(r.choices.size()); });
    number("getChoice", [](const LobbyRow& r) { return r.choice; });
    lobby->method("choiceName", [this](Vm&, const Value&, Args a) {
        const LobbyRow* r = row(arg_text(a, 0), arg_int(a, 1, -1));
        const int k = arg_int(a, 2, -1);
        return Value::string(r && k >= 0 && size_t(k) < r->choices.size() ? plain(r->choices[size_t(k)]) : std::string());
    });
    lobby->method("act", [this](Vm&, const Value&, Args a) {
        // (copies: what it does may show another view)
        const std::string list = arg_text(a, 0), verb = arg_text(a, 2);
        if (on_act) on_act(list, arg_int(a, 1, -1), verb, arg_int(a, 3));
        return Value{};
    });
    lobby->method("fail", [this](Vm&, const Value&, Args a) {
        failure_ = arg_text(a, 0, "the page could not start");
        return Value{};
    });
    rt.vm().root()->define("lobby", object_value(lobby));
}

} // namespace gt4r::menu
