#pragma once
// The race menus' car table (the quick-* pages' Grid1 .. Grid6) with a field of more than six cars. The disc's pages have six
// rows: they show six places of the field at a time (menu::QuickWork::first_row, the player's among them when the page opens),
// and Up / Down, L1 / R1, the wheel or a tap on the line under the table go through the others.
// Arcade's page (quick-arcade) has the cars' power, weight and tires too. Its script takes the last row for the player's: that
// one's power is in the player's unit with the Quick Tune counted, the others' in PS under the same heading. Here every row's
// is in the unit of the heading, and the Quick Tune is the player's car's, wherever it starts.

#include "gt4r/app/app.h"
#include "gt4r/app/menu_painter.h"
#include "gt4r/menu/race_natives.h"
#include "gt4r/menu/runtime.h"

#include "gt4r/base/types.h"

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
        if (!find(rt) || !longer(rt)) return;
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
        if (cell(0, "PS") && written_ != figures_text()) figures(rt); // (a new page's, or the page's script wrote its last row)
        if (!longer(rt)) return;
        for (int k = 0; k < kRows; ++k)
            if (const std::shared_ptr<menu::LiveWidget> n = cell(k, "GridNumber"))
                if (const std::string place = std::to_string(first_ + k + 1); n->data.text("text") != place) n->set_property("text", script::Value::string(place));
    }

    // The line under the table: the places shown, of how many. `x`, `scale`: where the pages' 640 x 480 are drawn.
    void draw(menu::Runtime& rt, Ui& ui, float x, float scale) {
        hint_ = {};
        if (!find(rt) || !longer(rt)) return;
        const std::string line = Ui::expand_prompts("{L1}  " + std::to_string(first_ + 1) + " - " + std::to_string(first_ + kRows) + " of " +
                                                    std::to_string(menu::quick_work(rt.game()).rows.size()) + "  {R1}");
        const float w = Ui::text_width(line), middle = x + 320 * scale, y = 345 * scale;
        hint_ = {middle - w / 2 - 6, y, w + 12, 14};
        ui.text(middle - w / 2, y, line, colors::kText);
    }

private:
    static constexpr int kRows = menu::QuickWork::kPageRows;

    static int last_first(menu::Runtime& rt) { return std::max(0, int(menu::quick_work(rt.game()).rows.size()) - kRows); }

    static bool longer(menu::Runtime& rt) { return last_first(rt) > 0; }

    // The shown page's table.
    bool find(menu::Runtime& rt) {
        menu::LiveWidget* const page = rt.current_page();
        if (!page || !page->child("Grid1") || !page->child("Grid1")->child("GridNumber") || !page->child("Grid6")) {
            page_ = nullptr;
            return false;
        }
        page_ = page;
        if (const std::shared_ptr<menu::LiveWidget> of = seen_.lock(); of.get() != page) {
            seen_ = page->self(), first_ = menu::quick_work(rt.game()).first_row(), colors_known_ = false, written_.clear();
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

    // MQuickWork as the scripts ask it, its rows counted from `first_` while this lives. (Else the scripts' own row numbers are
    // the page's as it opened: the Quick Tune reads the player's.)
    struct Rows {
        Rows(menu::Runtime& runtime, int first) : rt(runtime), w(menu::quick_work(runtime.game())) {
            work = rt.vm().call(rt.vm().lookup("main::menu::MQuickWork"), {});
            w.scrolled_to = first;
        }
        ~Rows() { w.scrolled_to = -1; }
        Rows(const Rows&) = delete;
        Rows& operator=(const Rows&) = delete;
        script::Value ask(const char* what, int row) const {
            const script::Value i[1] = {script::Value::integer(row)};
            return rt.vm().call(rt.vm().attribute(work, what), i);
        }
        menu::Runtime& rt;
        menu::QuickWork& w;
        script::Value work;
    };

    void write(int row, const char* column, const script::Value& v) const {
        if (const std::shared_ptr<menu::LiveWidget> c = cell(row, column)) c->set("text", v);
    }

    // The rows from `first_`, each cell as the pages' scripts write it (ArcadeRoot, ChampionshipRoot, AfterRoot).
    void fill(menu::Runtime& rt) {
        using script::Value;
        script::Vm& vm = rt.vm();
        {
            const Rows rows(rt, first_);
            for (int k = 0; k < kRows; ++k) {
                write(k, "CarName", rows.ask("getGridCarName", k));
                if (const std::shared_ptr<menu::LiveWidget> chip = cell(k, "ColorChip")) {
                    const Value color[1] = {rows.ask("getColorChipInfo", k)};
                    vm.call(vm.attribute(menu::widget_value(chip), "setColor"), color);
                }
                // (a championship's points: before a race those so far; after it the race's and the total)
                if (cell(k, "Total")) write(k, "Total", rows.ask("getPower", k));
                if (cell(k, "Point")) write(k, "Point", rows.ask(cell(k, "Total") ? "getWeight" : "getPower", k));
                if (cell(k, "Time")) {
                    const Value time[1] = {rows.ask("getGridTime", k)};
                    write(k, "Time", vm.call(vm.lookup("main::menu::MUtility::GetTimeString"), time));
                }
                const bool mine = first_ + k == rows.w.get("playerGridNumber");
                for (size_t c = 0; c < kColumns.size(); ++c)
                    if (const std::shared_ptr<menu::LiveWidget> t = cell(k, kColumns[c])) t->set_property("text_color", colors_[c][mine]);
            }
        }
        if (cell(0, "PS")) figures(rt);
    }

    // Arcade's columns: each car's power in the player's unit, its weight and tires; the player's as the Quick Tune has it
    // (the script's updateMyCarInfo, whole numbers cut as there).
    void figures(menu::Runtime& rt) {
        using script::Value;
        script::Vm& vm = rt.vm();
        const Rows rows(rt, first_);
        const int cars = std::min(kRows, int(rows.w.rows.size()));
        const Value tires = vm.attribute(menu::widget_value(page_->self()), "setTireText");
        for (int k = 0; k < cars; ++k) {
            const bool mine = first_ + k == rows.w.get("playerGridNumber");
            const s32 power = s32(rows.ask("getPower", k).as_float()) * (100 + (mine ? rows.w.get("QuickTunePowerLevel") : 0)) / 100;
            const s32 weight = s32(rows.ask("getWeight", k).as_float()) * (100 + (mine ? rows.w.get("QuickTuneWeightLevel") : 0)) / 100;
            const Value ps[1] = {Value::integer(power)};
            write(k, "PS", power ? vm.call(vm.lookup("main::menu::MUnit::GetPowerForDisplay"), ps) : Value::string("--"));
            write(k, "KG", Value::integer(weight));
            if (tires.kind == script::Kind::Function) {
                const Value tire[3] = {rt.context(), Value::integer(k), mine ? Value::integer(rows.w.get("QuickTuneFrontTireType")) : rows.ask("getTireType", k)};
                vm.call(tires, tire);
            }
        }
        written_ = figures_text();
    }

    // Those columns as they are now.
    std::string figures_text() const {
        std::string t;
        for (int k = 0; k < kRows; ++k)
            for (const char* column : {"PS", "KG", "Tire"})
                if (const std::shared_ptr<menu::LiveWidget> c = cell(k, column)) t += c->data.text("text") + "|";
        return t;
    }

    static constexpr std::array<const char*, 7> kColumns = {"CarName", "GridNumber", "PS", "KG", "Point", "Total", "Time"};
    menu::LiveWidget* page_ = nullptr;      // the shown page (this call's)
    std::weak_ptr<menu::LiveWidget> seen_;  // the page `first_` belongs to
    int first_ = 0;                         // the first row's place in the field, from 0
    bool colors_known_ = false;
    std::string written_;                   // figures_text() as figures() left them
    std::array<std::array<script::Value, 2>, kColumns.size()> colors_; // another's, the player's
    SDL_FRect hint_{};
};

} // namespace gt4r
