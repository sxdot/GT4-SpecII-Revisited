#pragma once
// The race menus' car table (the quick-* pages' Grid1 .. Grid6) with a field of more than six cars. The disc's pages have six
// rows: they show six places of the field at a time (menu::QuickWork::first_row, the player's among them when the page opens),
// and Up / Down, L1 / R1, the wheel or a tap on the line under the table go through the others.

#include "gt4r/app/app.h"
#include "gt4r/app/menu_painter.h"
#include "gt4r/menu/race_natives.h"
#include "gt4r/menu/runtime.h"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gt4r {

class GridRows {
public:
    // After the keys and the pointer reach the page, before its update: the table's own keys taken from it.
    void take_keys(App& app, menu::Runtime& rt) {
        if (!find(rt)) return;
        int by = 0;
        if (rt.take_key(menu::Key::Up)) --by;
        if (rt.take_key(menu::Key::Down)) ++by;
        if (rt.take_key(menu::Key::L1)) by -= kRows;
        if (rt.take_key(menu::Key::R1)) by += kRows;
        for (const gt3r::PointerInput::Action& a : app.pointer()) {
            using Kind = gt3r::PointerInput::Action::Kind;
            if (a.kind == Kind::Wheel && a.wheel != 0) by += a.wheel > 0 ? -1 : 1;
            if (a.kind == Kind::Click && hint_.w > 0 && a.x >= hint_.x && a.x < hint_.x + hint_.w && a.y >= hint_.y && a.y < hint_.y + hint_.h)
                by += a.x < hint_.x + hint_.w / 2 ? -kRows : kRows;
        }
        const int want = std::clamp(first_ + by, 0, last_first(rt));
        if (want == first_) return;
        if (!colors_known_) learn_colors(rt);
        first_ = want;
        fill(rt);
    }

    // After the page's update, before it is drawn: the rows' places.
    void tidy(menu::Runtime& rt) {
        if (!find(rt)) return;
        for (int k = 0; k < kRows; ++k)
            if (const std::shared_ptr<menu::LiveWidget> n = cell(k, "GridNumber"))
                if (const std::string place = std::to_string(first_ + k + 1); n->data.text("text") != place) n->set_property("text", script::Value::string(place));
    }

    // The line under the table: the places shown, of how many. `x`, `scale`: where the pages' 640 x 480 are drawn.
    void draw(menu::Runtime& rt, Ui& ui, float x, float scale) {
        hint_ = {};
        if (!find(rt)) return;
        const std::string line = Ui::expand_prompts("{L1}  " + std::to_string(first_ + 1) + " - " + std::to_string(first_ + kRows) + " of " +
                                                    std::to_string(menu::quick_work(rt.game()).rows.size()) + "  {R1}");
        const float w = Ui::text_width(line), middle = x + 320 * scale, y = 345 * scale;
        hint_ = {middle - w / 2 - 6, y, w + 12, 14};
        ui.text(middle - w / 2, y, line, colors::kText);
    }

private:
    static constexpr int kRows = menu::QuickWork::kPageRows;

    static int last_first(menu::Runtime& rt) { return std::max(0, int(menu::quick_work(rt.game()).rows.size()) - kRows); }

    // The shown page's table, when the field has more cars than it has rows.
    bool find(menu::Runtime& rt) {
        menu::LiveWidget* const page = rt.current_page();
        if (!page || last_first(rt) == 0 || !page->child("Grid1") || !page->child("Grid1")->child("GridNumber") || !page->child("Grid6")) {
            // (another page over it, the Quick Tune: the same table comes back as it was)
            page_ = nullptr;
            return false;
        }
        page_ = page;
        if (const std::shared_ptr<menu::LiveWidget> of = seen_.lock(); of.get() != page) {
            seen_ = page->self(), first_ = menu::quick_work(rt.game()).first_row(), colors_known_ = false;
        }
        return true;
    }

    std::shared_ptr<menu::LiveWidget> cell(int row, const char* column) const {
        const std::shared_ptr<menu::LiveWidget> r = page_->child("Grid" + std::to_string(row + 1));
        return r ? r->child(column) : nullptr;
    }

    // Each column's colors as the page's script left them: the player's row's, and another's.
    void learn_colors(menu::Runtime& rt) {
        const menu::QuickWork& w = menu::quick_work(rt.game());
        const int mine = w.get("playerGridNumber") - w.first_row();
        colors_known_ = true;
        for (size_t c = 0; c < kColumns.size(); ++c) {
            const std::shared_ptr<menu::LiveWidget> other = cell(mine == 0 ? 1 : 0, kColumns[c]);
            const std::shared_ptr<menu::LiveWidget> own = mine >= 0 && mine < kRows ? cell(mine, kColumns[c]) : nullptr;
            colors_[c][0] = other ? other->get("text_color") : script::Value{};
            colors_[c][1] = own ? own->get("text_color") : colors_[c][0];
        }
    }

    // The rows from `first_`, each cell as the pages' scripts write it (ArcadeRoot, ChampionshipRoot, AfterRoot).
    void fill(menu::Runtime& rt) {
        using script::Value;
        menu::QuickWork& w = menu::quick_work(rt.game());
        script::Vm& vm = rt.vm();
        const Value work = vm.call(vm.lookup("main::menu::MQuickWork"), {});
        w.scrolled_to = first_;
        try {
            for (int k = 0; k < kRows; ++k) {
                const auto ask = [&](const char* what) {
                    const Value i[1] = {Value::integer(k)};
                    return vm.call(vm.attribute(work, what), i);
                };
                const auto write = [&](const char* column, const Value& v) {
                    if (const std::shared_ptr<menu::LiveWidget> c = cell(k, column)) c->set("text", v);
                };
                write("CarName", ask("getGridCarName"));
                if (const std::shared_ptr<menu::LiveWidget> chip = cell(k, "ColorChip")) {
                    const Value color[1] = {ask("getColorChipInfo")};
                    vm.call(vm.attribute(menu::widget_value(chip), "setColor"), color);
                }
                if (cell(k, "PS")) {
                    const Value power = ask("getPower");
                    write("PS", power.truthy() ? power : Value::string("--"));
                }
                if (cell(k, "KG")) write("KG", ask("getWeight"));
                // (a championship's points: before a race those so far; after it the race's and the total)
                if (cell(k, "Total")) write("Total", ask("getPower"));
                if (cell(k, "Point")) write("Point", ask(cell(k, "Total") ? "getWeight" : "getPower"));
                if (cell(k, "Time")) {
                    const Value time[1] = {ask("getGridTime")};
                    write("Time", vm.call(vm.lookup("main::menu::MUtility::GetTimeString"), time));
                }
                // (the tires' column: every car of a race has the race's kind)
                const bool mine = first_ + k == w.get("playerGridNumber");
                for (size_t c = 0; c < kColumns.size(); ++c)
                    if (const std::shared_ptr<menu::LiveWidget> t = cell(k, kColumns[c])) t->set_property("text_color", colors_[c][mine]);
            }
        } catch (...) {
            w.scrolled_to = -1;
            throw;
        }
        w.scrolled_to = -1; // (the scripts' own row numbers stay the page's as it opened: the Quick Tune reads the player's)
    }

    static constexpr std::array<const char*, 7> kColumns = {"CarName", "GridNumber", "PS", "KG", "Point", "Total", "Time"};
    menu::LiveWidget* page_ = nullptr;      // the shown page (this call's)
    std::weak_ptr<menu::LiveWidget> seen_;  // the page `first_` belongs to
    int first_ = 0;                         // the first row's place in the field, from 0
    bool colors_known_ = false;
    std::array<std::array<script::Value, 2>, kColumns.size()> colors_; // another's, the player's
    SDL_FRect hint_{};
};

} // namespace gt4r
