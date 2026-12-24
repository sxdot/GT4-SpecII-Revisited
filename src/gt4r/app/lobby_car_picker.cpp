#include "gt4r/app/lobby_car_picker.h"

#include "gt4r/app/app.h"

#include "base/config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace gt4r {

namespace {

constexpr const char *kMakers = "By maker", *kGarage = "Garage", *kFind = "Find a car", *kFastest = "Fastest cars", *kRally = "Rally cars",
                     *kFavorites = "Favorites", *kRecent = "Recent cars", *kEvery = "Every car";
constexpr int kPowers[] = {0, 150, 200, 250, 300, 400, 500, 600, 800, 1000};
constexpr int kFindRows = 6; // text, sort, power, drivetrain, race cars, clear

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool car_less(const CarCatalog::Car* a, const CarCatalog::Car* b) {
    const std::string x = lower(a->name), y = lower(b->name);
    return x != y ? x < y : a->label < b->label;
}
int hp(float ps) { return int(std::lround(ps * 0.98619f)); }
std::string number(float v) { return std::to_string(int(std::lround(v))); }
int color_of(const std::array<u8, 3>& c) { return int(c[0]) | int(c[1]) << 8 | int(c[2]) << 16; }

} // namespace

LobbyCarPicker::LobbyCarPicker(App& app, std::shared_ptr<CarCatalog> cars, CarPickerOptions options, std::function<void(const PickedCar&)> chosen)
    : app_(app), cars_(std::move(cars)), o_(std::move(options)), chosen_(std::move(chosen)) {
    for (const CarCatalog::Car& c : cars_->cars())
        if (!o_.allowed || o_.allowed(c)) allowed_.push_back(&c), makers_[c.maker.empty() ? "Other" : c.maker].push_back(&c);
    for (auto& [name, list] : makers_) maker_names_.push_back(name), std::stable_sort(list.begin(), list.end(), car_less);
    std::sort(maker_names_.begin(), maker_names_.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
    favorites_ = merged_favorites(app.config(), o_.favorites);
    garage_favorites_ = picker_config_list(app.config(), "favorite_garage");
    for (const std::string& entry : picker_config_list(app.config(), "recent")) {
        const size_t colon = entry.rfind(':');
        const std::string label = entry.substr(0, colon);
        if (cars_->find(label)) recent_.push_back({label, colon == std::string::npos ? 0 : std::clamp(std::atoi(entry.c_str() + colon + 1), 0, 127)});
    }
    top_ = {kMakers};
    if (o_.garage_chosen) top_.push_back(kGarage);
    for (const char* list : {kFind, kFastest, kRally, kFavorites, kRecent, kEvery}) top_.push_back(list);
    open(Page::Top, "");
}

std::string LobbyCarPicker::subtitle() const {
    const auto cars = [](size_t n) { return std::to_string(n) + (n == 1 ? " car" : " cars"); };
    switch (stack_.back().page) {
    case Page::Makers: return std::to_string(maker_names_.size()) + " makers";
    case Page::Cars:
    case Page::Find: return cars(list_.size());
    case Page::Colors: return "Choose its color";
    default: return cars(allowed_.size());
    }
}

void LobbyCarPicker::open(Page page, const std::string& what) {
    if (!stack_.empty()) stack_.back().focus = at_;
    stack_.push_back({page, what, 0});
    int focus = 0;
    const CarCatalog::Car* now = cars_->find(o_.now.label);
    if (page == Page::Makers && now)
        focus = int(std::find(maker_names_.begin(), maker_names_.end(), now->maker.empty() ? "Other" : now->maker) - maker_names_.begin());
    if (page == Page::Colors) focus = paint_of(color_car_->label);
    if (page == Page::Cars) {
        list_cars(what);
        if (what != kFastest && what != kGarage)
            for (size_t i = 0; i < list_.size(); ++i)
                if (list_[i].garage < 0 && list_[i].car == now) focus = int(i);
    }
    if (page == Page::Find) find();
    build(focus);
}

void LobbyCarPicker::back() {
    if (stack_.size() <= 1) {
        done_ = true;
        return;
    }
    stack_.pop_back();
    if (stack_.back().page == Page::Cars) list_cars(stack_.back().what);
    if (stack_.back().page == Page::Find) find();
    build(stack_.back().focus);
}

// The page's rows; a new list for the script when it is another page.
void LobbyCarPicker::build(int focus) {
    const State& s = stack_.back();
    menu::LobbyRows rows;
    first_car_ = 0;
    const auto add = [&](std::string label, std::string value, std::string note, bool opens = true) -> menu::LobbyRow& {
        menu::LobbyRow& r = rows.emplace_back();
        r.label = std::move(label), r.value = std::move(value), r.note = std::move(note), r.opens = opens;
        return r;
    };
    switch (s.page) {
    case Page::Top:
        title_ = o_.title;
        for (const std::string& what : top_) {
            if (what == kMakers) add(what, std::to_string(maker_names_.size()) + " makers", "The cars of one maker.");
            else if (what == kGarage) add(what, std::to_string(o_.garage.size()), "Gran Turismo mode's cars from your saved game, with their parts and settings.");
            else if (what == kFind) add(what, query_.empty() && !max_power_ && !drive_ && !race_only_ ? "" : "Filters on", "Search by name, sort by speed, filter by power and drivetrain.");
            else if (what == kFastest) add(what, "", "Every car by its estimated top speed.");
            else if (what == kRally) add(what, "", "Rally cars, WRC and Pikes Peak.");
            else if (what == kFavorites) add(what, std::to_string(favorites_.size() + (o_.garage_chosen ? garage_favorites_.size() : 0)), "The cars you marked with Square.");
            else if (what == kRecent) add(what, std::to_string(recent_.size()), "The cars you chose lately.");
            else add(what, std::to_string(allowed_.size()), "Every car by name.");
        }
        break;
    case Page::Makers:
        title_ = "Makers";
        for (const std::string& name : maker_names_) {
            const std::vector<const CarCatalog::Car*>& list = makers_[name];
            const std::string country = maker_country(list.front()->maker_key);
            menu::LobbyRow& r = add(name, std::to_string(list.size()) + (list.size() == 1 ? " car" : " cars") + (country.empty() ? "" : "   " + country), "Choose a maker.");
            if (!list.front()->maker_key.empty()) r.image = "piece/tuner_logo/" + list.front()->maker_key + ".img";
        }
        break;
    case Page::Cars:
        title_ = s.what;
        add_cars(rows, s.what == kFastest);
        if (list_.empty()) add(s.what == kGarage ? "No garage cars you may race here" : "No cars here", "", "", false).enabled = false;
        break;
    case Page::Find: {
        title_ = kFind;
        menu::LobbyRow& text = add("Name", query_.empty() ? "Any" : query_, "A car's or a maker's name.", false);
        text.mark = !query_.empty();
        const auto choice = [&](const char* label, std::vector<std::string> names, int now, const char* note) {
            menu::LobbyRow& r = add(label, names[size_t(now)], note, false);
            r.arrows = true, r.choices = std::move(names), r.choice = now;
        };
        choice("Sort", {"Name", "Fastest first", "Slowest first"}, sort_, "Fastest and slowest go by the estimated top speed.");
        std::vector<std::string> powers;
        for (int p : kPowers) powers.push_back(p ? "Up to " + std::to_string(p) + " HP" : "Any");
        choice("Max power", std::move(powers), max_power_, "The most power a car may have.");
        choice("Drivetrain", {"Any", "FR", "FF", "4WD", "MR", "RR"}, drive_, "Cars with one drivetrain.");
        choice("Race cars only", {"Off", "On"}, race_only_, "Race cars alone.");
        add("Clear", "", "Every car again.", false).enabled = !query_.empty() || sort_ || max_power_ || drive_ || race_only_;
        first_car_ = kFindRows;
        add_cars(rows, sort_ != 0);
        if (list_.empty()) add("No cars match", "", "", false).enabled = false;
        break;
    }
    case Page::Colors:
        title_ = color_car_->name;
        for (const CarCatalog::Paint& p : cars_->paints(color_car_->label)) add(p.name, "", "Race in this color.", false).color = color_of(p.rgb);
        break;
    }
    shown_ = std::make_shared<const menu::LobbyRows>(std::move(rows));
    focus_ = at_ = std::clamp(focus, 0, std::max(0, int(shown_->size()) - 1));
    ++serial_;
}

void LobbyCarPicker::add_cars(menu::LobbyRows& rows, bool speeds) {
    for (size_t i = 0; i < list_.size(); ++i) {
        const Entry& e = list_[i];
        menu::LobbyRow& r = rows.emplace_back();
        r.label = e.car->name, r.opens = e.garage < 0 && o_.colors;
        int ps = cars_->display_ps(*e.car);
        if (e.garage >= 0) {
            const CarPickerOptions::GarageCar& g = o_.garage[size_t(e.garage)];
            if (int(g.power_ps) > 0) ps = int(g.power_ps);
            r.mark = std::find(garage_favorites_.begin(), garage_favorites_.end(), garage_key(e.garage)) != garage_favorites_.end();
            r.detail = "Garage", r.note = "Race it as built.   Square: favorite or not.";
        } else {
            r.mark = favorite(e.car->label);
            r.note = o_.colors ? "Choose its color.   Square: favorite or not." : "Race it.   Square: favorite or not.";
            // (two cars of one name: their labels tell them apart)
            if ((i > 0 && list_[i - 1].car->name == e.car->name) || (i + 1 < list_.size() && list_[i + 1].car->name == e.car->name)) r.detail = e.car->label;
        }
        if (speeds)
            if (const float kmh = speed_of(e.car); kmh > 0) r.value = number(kmh) + " km/h   ";
        r.value += ps > 0 ? std::to_string(hp(float(ps))) + " HP" : "- HP";
        if (e.car->layout()[0]) r.value += std::string("   ") + e.car->layout();
    }
}

void LobbyCarPicker::list_cars(const std::string& what) {
    list_.clear();
    const auto all = [&](const std::vector<const CarCatalog::Car*>& from) {
        for (const CarCatalog::Car* c : from) list_.push_back({c, -1});
    };
    const auto by_name = [](const Entry& a, const Entry& b) { return car_less(a.car, b.car); };
    if (what == kFastest) all(allowed_), sort_by_speed(list_, true);
    else if (what == kEvery) all(allowed_), std::stable_sort(list_.begin(), list_.end(), by_name);
    else if (what == kRally) {
        for (const CarCatalog::Car* c : allowed_) { // (the disc marks none: its name or label says so)
            const std::string t = lower(c->name + " " + c->label);
            if (t.find("rally") != std::string::npos || t.find("wrc") != std::string::npos || t.find("pikes") != std::string::npos) list_.push_back({c, -1});
        }
        std::stable_sort(list_.begin(), list_.end(), by_name);
    } else if (what == kFavorites) {
        for (const std::string& label : favorites_)
            if (const CarCatalog::Car* c = cars_->find(label); c && (!o_.allowed || o_.allowed(*c))) list_.push_back({c, -1});
        if (o_.garage_chosen)
            for (size_t k = 0; k < o_.garage.size(); ++k)
                if (std::find(garage_favorites_.begin(), garage_favorites_.end(), garage_key(int(k))) != garage_favorites_.end())
                    if (const CarCatalog::Car* c = cars_->find(o_.garage[k].label)) list_.push_back({c, int(k)});
    } else if (what == kGarage) {
        for (size_t k = 0; k < o_.garage.size(); ++k)
            if (const CarCatalog::Car* c = cars_->find(o_.garage[k].label)) list_.push_back({c, int(k)});
    } else if (what == kRecent) {
        for (const PickedCar& r : recent_)
            if (const CarCatalog::Car* c = cars_->find(r.label); c && (!o_.allowed || o_.allowed(*c))) list_.push_back({c, -1});
    } else if (const auto it = makers_.find(what); it != makers_.end()) all(it->second);
}

void LobbyCarPicker::find() {
    static constexpr int kDrives[] = {-1, 0, 1, 2, 3, 4};
    list_.clear();
    const std::string q = lower(query_);
    for (const CarCatalog::Car* c : allowed_) {
        const int ps = cars_->display_ps(*c);
        if (max_power_ && (ps <= 0 || float(ps) * 0.98619f > float(kPowers[max_power_]) + 0.5f)) continue;
        if (drive_ && c->drivetrain != kDrives[drive_]) continue;
        if (race_only_ && !c->race_car()) continue;
        if (!q.empty() && lower(c->name).find(q) == std::string::npos && lower(c->maker).find(q) == std::string::npos && lower(c->label).find(q) == std::string::npos) continue;
        list_.push_back({c, -1});
    }
    if (sort_) sort_by_speed(list_, sort_ == 1);
    else std::stable_sort(list_.begin(), list_.end(), [](const Entry& a, const Entry& b) { return car_less(a.car, b.car); });
}

void LobbyCarPicker::searched() {
    if (stack_.back().page != Page::Find) return;
    find();
    build(0);
}

float LobbyCarPicker::speed_of(const CarCatalog::Car* c) {
    if (const auto it = speeds_.find(c->label); it != speeds_.end()) return it->second;
    return speeds_[c->label] = cars_->stats(c->label).top_speed_kmh;
}
// By the estimated top speed, then power, then name; cars without one last either way.
void LobbyCarPicker::sort_by_speed(std::vector<Entry>& cars, bool fastest_first) {
    std::stable_sort(cars.begin(), cars.end(), [&](const Entry& a, const Entry& b) {
        const float x = speed_of(a.car), y = speed_of(b.car);
        if ((x > 0) != (y > 0)) return x > 0;
        if (x != y) return fastest_first ? x > y : x < y;
        const int p = cars_->display_ps(*a.car), q = cars_->display_ps(*b.car);
        if (p != q) return fastest_first ? p > q : p < q;
        return a.car->name < b.car->name;
    });
}

int LobbyCarPicker::paint_of(const std::string& label) const {
    if (label == o_.now.label) return o_.now.paint;
    for (const PickedCar& r : recent_)
        if (r.label == label) return r.paint;
    return 0;
}
bool LobbyCarPicker::favorite(const std::string& label) const { return std::find(favorites_.begin(), favorites_.end(), label) != favorites_.end(); }
std::string LobbyCarPicker::garage_key(int at) const {
    const CarPickerOptions::GarageCar& g = o_.garage[size_t(at)];
    return g.label + ":" + std::to_string(g.paint) + ":" + std::to_string(g.slot);
}

void LobbyCarPicker::toggle_favorite(const Entry& e) {
    const auto flip = [](std::vector<std::string>& v, const std::string& s) {
        const auto it = std::find(v.begin(), v.end(), s);
        if (it != v.end()) v.erase(it);
        else v.push_back(s);
    };
    const auto drop = [](std::vector<std::string>& v, const std::string& s) { v.erase(std::remove(v.begin(), v.end(), s), v.end()); };
    gt3r::IniDocument& cfg = app_.config();
    if (e.garage >= 0) {
        flip(garage_favorites_, garage_key(e.garage));
        set_picker_config_list(cfg, "favorite_garage", garage_favorites_);
    } else {
        const std::string& label = e.car->label;
        std::vector<std::string> marked = picker_favorite_labels(cfg), unmarked = picker_unfavorite_labels(cfg);
        if (favorite(label)) {
            drop(marked, label);
            // (a saved game's favorite is unmarked here: the save is not written)
            if (std::find(o_.favorites.begin(), o_.favorites.end(), label) != o_.favorites.end() && std::find(unmarked.begin(), unmarked.end(), label) == unmarked.end())
                unmarked.push_back(label);
        } else {
            drop(unmarked, label);
            if (std::find(marked.begin(), marked.end(), label) == marked.end()) marked.push_back(label);
        }
        set_picker_config_list(cfg, "favorite", marked);
        set_picker_config_list(cfg, "unfavorite", unmarked);
        favorites_ = merged_favorites(cfg, o_.favorites);
    }
    app_.save_config();
    if (stack_.back().page == Page::Cars) list_cars(stack_.back().what);
    build(at_);
}

void LobbyCarPicker::finish(const PickedCar& picked) {
    recent_.erase(std::remove_if(recent_.begin(), recent_.end(), [&](const PickedCar& r) { return r.label == picked.label; }), recent_.end());
    recent_.insert(recent_.begin(), picked);
    if (recent_.size() > 12) recent_.resize(12);
    std::vector<std::string> entries;
    for (const PickedCar& r : recent_) entries.push_back(r.label + ":" + std::to_string(r.paint));
    set_picker_config_list(app_.config(), "recent", entries);
    app_.save_config();
    done_ = true;
    chosen_(picked);
}

void LobbyCarPicker::choose(const Entry& e) {
    if (e.garage >= 0) {
        done_ = true;
        o_.garage_chosen(e.garage);
    } else if (!o_.colors) finish({e.car->label, paint_of(e.car->label)});
    else color_car_ = e.car, open(Page::Colors, "");
}

void LobbyCarPicker::act(int row, const std::string& verb, int arg) {
    if (done_ || row < 0 || size_t(row) >= shown_->size()) return;
    at_ = row;
    if (verb == "focus") return;
    const bool press = verb == "press";
    const int k = row - first_car_;
    const Page page = stack_.back().page;
    const bool car_row = (page == Page::Cars || page == Page::Find) && k >= 0 && size_t(k) < list_.size();
    if (verb == "other") {
        if (car_row) toggle_favorite(list_[size_t(k)]);
        return;
    }
    if (car_row) {
        if (press) choose(Entry(list_[size_t(k)]));
        return;
    }
    if (page == Page::Top && press) {
        const std::string what = top_[size_t(row)];
        open(what == kMakers ? Page::Makers : what == kFind ? Page::Find : Page::Cars, what);
    } else if (page == Page::Makers && press) open(Page::Cars, maker_names_[size_t(row)]);
    else if (page == Page::Colors && press) finish({color_car_->label, row});
    else if (page == Page::Find) {
        const auto step = [&](int now, int n) { return verb == "choose" ? std::clamp(arg, 0, n - 1) : (now + (arg < 0 ? n - 1 : 1)) % n; };
        switch (row) {
        case 0:
            if (press) search_asked_ = true;
            return;
        case 1: sort_ = step(sort_, 3); break;
        case 2: max_power_ = step(max_power_, int(std::size(kPowers))); break;
        case 3: drive_ = step(drive_, 6); break;
        case 4: race_only_ = step(race_only_, 2) != 0; break;
        case 5:
            if (!press) return;
            query_.clear(), sort_ = max_power_ = drive_ = 0, race_only_ = false;
            break;
        default: return;
        }
        find();
        build(row);
    }
}

const LobbyCarPicker::Car& LobbyCarPicker::car() {
    const Page page = stack_.back().page;
    const CarCatalog::Car* c = nullptr;
    int garage = -1, paint = 0;
    if (page == Page::Colors) c = color_car_, paint = at_;
    else if (const int k = at_ - first_car_; (page == Page::Cars || page == Page::Find) && k >= 0 && size_t(k) < list_.size())
        c = list_[size_t(k)].car, garage = list_[size_t(k)].garage, paint = garage >= 0 ? o_.garage[size_t(garage)].paint : paint_of(c->label);
    const std::string key = c ? c->label + ":" + std::to_string(paint) + ":" + std::to_string(garage) : std::string();
    if (key == car_key_) return car_;
    car_key_ = key, car_ = {};
    if (!c) return car_;
    car_.label = c->label, car_.name = c->name, car_.paint = paint;
    CarCatalog::Stats stats = cars_->stats(c->label);
    float ps = cars_->display_ps(*c) > 0 ? float(cars_->display_ps(*c)) : stats.power_ps;
    if (garage >= 0) { // as built
        const CarPickerOptions::GarageCar& g = o_.garage[size_t(garage)];
        if (g.power_ps > 0) ps = float(g.power_ps);
        if (g.weight_kg > 0) stats.weight_kg = float(g.weight_kg);
        if (g.top_speed_kmh > 0) stats.top_speed_kmh = g.top_speed_kmh;
    }
    std::string first = c->maker;
    const auto more = [](std::string& s, const std::string& t) { if (!t.empty()) s += (s.empty() ? "" : "   ") + t; };
    more(first, c->year > 0 ? std::to_string(c->year) : "");
    more(first, c->race_car() ? "Race car" : "");
    if (!first.empty()) car_.facts.push_back(first);
    if (ps > 0) car_.facts.push_back(std::to_string(hp(ps)) + " HP (" + number(ps) + " PS)");
    if (stats.top_speed_kmh > 0) car_.facts.push_back(number(stats.top_speed_kmh) + " km/h (" + number(stats.top_speed_kmh * 0.621371f) + " mph) est.");
    std::string last = c->layout();
    more(last, stats.weight_kg > 0 ? number(stats.weight_kg) + " kg" : "");
    more(last, stats.torque_kgfm > 0 ? number(stats.torque_kgfm) + " kgfm" : "");
    if (!last.empty()) car_.facts.push_back(last);
    car_.bars = car_performance(*cars_, *c, stats, ps);
    return car_;
}

} // namespace gt4r
