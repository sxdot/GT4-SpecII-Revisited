#include "gt4r/menu/title_page.h"

#include "gt4r/base/app_words.h"
#include "gt4r/menu/layout.h"
#include "gt4r/menu/project.h"
#include "gt4r/menu/runtime.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace gt4r::menu {

using script::Args;
using script::Kind;
using script::Value;
using script::Vm;

namespace {

constexpr const char* kTitle = "ArcadeProject::TopRoot";
constexpr const char* kResume = "ResumeRace";
constexpr const char* kLeaderboards = "Leaderboards";
constexpr float kRow = 26; // how much taller the list is, for one row more

std::shared_ptr<script::Array> button_list(const LiveWidget& page) {
    const auto it = page.members.find("button_list");
    return it == page.members.end() ? nullptr : it->second->value.as<script::Array>();
}

std::shared_ptr<LiveWidget> list_box(const LiveWidget& page) {
    const std::shared_ptr<LiveWidget> scroll = page.child("StartScroll");
    return scroll ? scroll->child("SelectBox") : nullptr;
}

// A row as the page's Arcade Mode, among the hidden ones the script copies its list from.
void add_row(Runtime& rt, const std::shared_ptr<LiveWidget>& page, const char* name, const char* text, void (Runtime::*ask)()) {
    const std::shared_ptr<LiveWidget> hidden = page->child("hidden"), model = hidden ? hidden->child("Arcade") : nullptr;
    if (!model || !model->child("label") || hidden->child(name)) return;
    const std::shared_ptr<LiveWidget> row = model->copy();
    row->name = name;
    row->set_property("name", Value::string(name));
    row->child("label")->set_property("key", Value::string(name));
    if (Project* files = rt.project()) files->reword(kTitle, name, text);
    row->define("onActivate", Vm::native("onActivate", [&rt, ask, name, weak = std::weak_ptr<LiveWidget>(page)](Vm& vm, const Value&, Args) {
        const Value sound = vm.lookup("main::sound"), ok = Value::string("ok");
        if (sound.p) vm.call(vm.attribute(sound, "play"), Args(&ok, 1));
        if (const auto top = weak.lock())
            if (const auto last = top->find("last_focused_name")) last->value = Value::string(name);
        (rt.*ask)();
        return Value::integer(2); // (taken)
    }));
    hidden->append(row);
}

// The hidden row `name` in the script's list right after (`after`) or before the row `beside`.
void list_row(LiveWidget& page, const char* name, const char* beside, bool after) {
    const std::shared_ptr<script::Array> list = button_list(page);
    const std::shared_ptr<LiveWidget> hidden = page.child("hidden"), row = hidden ? hidden->child(name) : nullptr;
    if (!list || !row) return;
    const auto at = [&](std::string_view n) {
        return std::find_if(list->items.begin(), list->items.end(), [&](const Value& v) {
            const auto w = v.as<LiveWidget>();
            return w && w->name == n;
        });
    };
    if (at(name) != list->items.end()) return;
    if (auto to = at(beside); to != list->items.end()) list->items.insert(after ? to + 1 : to, widget_value(row));
}

void write_subtitle(LiveWidget& page, Runtime& rt) {
    const std::shared_ptr<LiveWidget> place = page.child("SpecII");
    if (!place || !place->child("bg")) return;
    // Its letters dark as the logo's, over a soft light made of the same letters around them.
    const auto letters = [&](const std::string& name, float dx, float dy, const char* color, const char* opacity) {
        const std::string text = "TextFace { name string {\"" + name + "\"} geometry rectangle {" + std::to_string(-60 + dx) + " " + std::to_string(dy) +
                                 " 324 31} skew vector {-16 0} font string {\"hb_24\"} scale_x digit {1.6} scale_y digit {1.3} align digit {1} text_color RGBA {" +
                                 color + " 255} opacity digit {" + opacity + "} text string {\"R-Spec\"} }";
        place->append(LiveWidget::build(parse_layout(std::string_view(text)), nullptr, &rt));
    };
    place->remove(place->child("bg"));
    int n = 0;
    for (const auto& [radius, count] : {std::pair{4.5f, 12}, std::pair{3.0f, 12}, std::pair{1.5f, 8}})
        for (int i = 0; i < count; ++i) {
            const float a = 6.2831853f * float(i) / float(count);
            letters("glow" + std::to_string(n++) + "_", radius * std::cos(a), radius * std::sin(a), "235 235 240", "0.05");
        }
    letters("bg", 0, 0, "30 30 34", "1");
}

} // namespace

void dress_title(Runtime& rt, LiveWidget& project, bool leaderboard) {
    const std::shared_ptr<LiveWidget> page = project.child("TopRoot");
    if (!page || page->path() != kTitle) return;
    write_subtitle(*page, rt);
    if (!button_list(*page) || !list_box(*page)) return;
    add_row(rt, page, kResume, app_words(rt.language()).resume_race, &Runtime::ask_resume);
    if (!leaderboard) return;
    add_row(rt, page, kLeaderboards, app_words(rt.language()).leaderboards, &Runtime::ask_leaderboard);
    list_row(*page, kLeaderboards, "GTmode", true);
    // One row more shown under the chosen one, the lower arrow under it.
    const std::shared_ptr<LiveWidget> scroll = page->child("StartScroll"), arrow = scroll->child("inc_arrow");
    if (const auto g = scroll->data.rect("geometry")) scroll->set_property("h", Value::number(g->h + kRow));
    if (arrow)
        if (const auto g = arrow->data.rect("geometry")) arrow->set_property("y", Value::number(g->y + kRow));
}

void before_title_opens(Runtime& rt, LiveWidget& page) {
    if (page.path() != kTitle) return;
    const std::shared_ptr<script::Array> list = button_list(page);
    if (!list) return;
    if (rt.title_resume) return list_row(page, kResume, "Arcade", false);
    std::erase_if(list->items, [](const Value& v) {
        const auto w = v.as<LiveWidget>();
        return w && w->name == kResume;
    });
}

void after_title_opened(Runtime& rt, LiveWidget& page) {
    if (page.path() != kTitle || !rt.title_resume) return;
    const std::shared_ptr<LiveWidget> box = list_box(page);
    if (!box || box->index() != 0 || box->children.size() < 2 || box->children[0]->name != kResume) return;
    if (const auto last = page.find("last_focused_name"); last && last->value.kind == Kind::String && last->value.as_string() == kResume) return;
    box->set_property("index", Value::integer(1));
}

void drop_title_resume(Runtime& rt) {
    LiveWidget* page = rt.current_page();
    if (!page || page->path() != kTitle) return;
    const std::shared_ptr<LiveWidget> box = list_box(*page), row = box ? box->child(kResume) : nullptr;
    if (!row) return;
    const int index = box->index();
    rt.remove_events_for(*row);
    box->remove(row);
    box->set_property("index", Value::integer(std::max(0, index - 1)));
    if (!box->children.empty()) rt.set_focus(*page, box->children[size_t(std::clamp(index - 1, 0, int(box->children.size()) - 1))]);
}

} // namespace gt4r::menu
