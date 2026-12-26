#include "gt4r/menu/dealer_kits.h"

#include "gt4r/menu/game_internal.h"
#include "gt4r/menu/runtime_internal.h"

#include <algorithm>

namespace gt4r::menu {

using script::Kind;
using script::Module;
using script::Value;

namespace {

struct Shown {
    LiveWidget* page = nullptr;
    std::shared_ptr<LiveWidget> box;        // the strip's select box
    std::shared_ptr<script::Variable> list; // the page's `current_car_list`
    size_t index = 0;
    std::string label;
};

std::optional<Shown> shown_car(Runtime& rt) {
    LiveWidget* page = rt.current_page();
    if (!page || rt.finished() || rt.project_name() != "gtmode" || page->name != "BuyCarRoot") return std::nullopt;
    const std::shared_ptr<LiveWidget> scroll = page->child("CarScroll");
    if (!scroll || !scroll->visible()) return std::nullopt;
    script::Vm& vm = rt.vm();
    const std::string root = "GTmodeProject::BuyCarRoot::";
    if (vm.lookup(root + "current_type").as_string() == "used" || !vm.lookup(root + "current_gcar").is_nil()) return std::nullopt;
    if (vm.lookup(root + "CarScroll::actor::out").truthy()) return std::nullopt; // (the strip away: the colors, or Buy)
    Shown s;
    s.page = page, s.box = scroll->child("SelectBox"), s.list = page->find("current_car_list");
    const std::vector<Value>* items = s.list ? s.list->value.items() : nullptr;
    if (!s.box || !items || s.box->index() < 0 || size_t(s.box->index()) >= items->size()) return std::nullopt;
    s.index = size_t(s.box->index());
    s.label = (*items)[s.index].as_string();
    if (s.label.empty()) return std::nullopt;
    return s;
}

std::optional<DealerKits> kits_of(Runtime& rt, const std::string& label) {
    const std::shared_ptr<GameNatives> n = natives_of(rt);
    if (!n) return std::nullopt;
    for (const auto& [base, kits] : n->db().kits)
        for (size_t i = 0; i < kits.size(); ++i)
            if (kits[i].label == label) return DealerKits{kits, int(i)};
    return std::nullopt;
}

// The strip's picture of a car, the kit's in place of the one it had.
void change_picture(LiveWidget& item, const std::string& from, const std::string& to) {
    const std::shared_ptr<LiveWidget> image = item.child("image");
    if (!image) return;
    std::string path = image->get("image_path").as_string();
    const size_t at = path.rfind("/" + from + ".");
    if (at == std::string::npos) return;
    path.replace(at + 1, from.size(), to);
    image->set("image_path", Value::string(path));
}

} // namespace

std::optional<DealerKits> dealer_kits(Runtime& rt) {
    const std::optional<Shown> s = shown_car(rt);
    return s ? kits_of(rt, s->label) : std::nullopt;
}

bool change_dealer_kit(Runtime& rt, int by) {
    const std::optional<Shown> s = shown_car(rt);
    const std::optional<DealerKits> k = s ? kits_of(rt, s->label) : std::nullopt;
    if (!k || k->kits.size() < 2) return false;
    const int count = int(k->kits.size());
    const std::string to = k->kits[size_t(((k->at + by) % count + count) % count)].label;
    // The page's list is the dealer's own: a copy of it with the kit in the car's place, so the page (its price, name, colors,
    // Buy, and the strip when it opens again after buying) has the kit's car there until it is left.
    std::vector<Value> cars = *s->list->value.items();
    cars[s->index] = Value::string(to);
    s->list->value = Value::array(std::move(cars));
    size_t row = 0;
    for (const std::shared_ptr<LiveWidget>& c : s->box->children) {
        if (row++ != s->index) continue;
        change_picture(*c, s->label, to);
        break;
    }
    const Value sound[1] = {Value::string("select")};
    rt.sound("sound", "play", sound);
    rt.queue_call(*s->page, "set_car", {rt.context()});
    return true;
}

} // namespace gt4r::menu
