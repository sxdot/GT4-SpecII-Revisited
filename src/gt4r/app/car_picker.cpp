// The app's car picker (car_picker.h).

#include "gt4r/app/car_picker.h"
#include "gt4r/app/app.h"
#include "gt4r/app/car_icon.h"
#include "gt4r/app/car_preview3d.h"
#include "gt4r/app/drag_scroll.h"
#include "gt4r/app/page.h"

#include "app/text_keyboard.h"
#include "app/ui_font.h"
#include "base/config.h"
#include "base/file.h"
#include "base/log.h"
#include "gt4r/formats/db/car_parts.h"
#include "formats/gs_memory.h"
#include "formats/tex1.h"
#include "gt4r/menu/project.h"
#include "gt4r/menu/save_editor.h"
#include "gt4r/net/psp_cars.h"
#include "gt4r/sim/program.h"
#include "gt4r/sim/showroom.h"

#include <algorithm>
#include <array>
#include <functional>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <map>
#include <set>

namespace gt4r {

bool can_show(std::string_view s) { return gt3r::ui_font::can_draw(s); }

const char* CarCatalog::Car::layout() const {
    static const char* const kLayouts[] = {"FR", "FF", "4WD", "MR", "RR"};
    return drivetrain >= 0 && drivetrain < 5 ? kLayouts[drivetrain] : "";
}

namespace {
// The picker's config lists ([car_picker] favorite_1..., unfavorite_1..., recent_1... as
// "label" or "label:paint"), numbered from 1 without gaps.
std::vector<std::string> config_list(const gt3r::IniDocument& config, const char* key) {
    std::vector<std::string> out;
    for (int i = 1;; ++i) {
        const std::optional<std::string> v = config.get("car_picker", std::string(key) + "_" + std::to_string(i));
        if (!v || v->empty()) break;
        out.push_back(*v);
    }
    return out;
}
void config_list_set(gt3r::IniDocument& config, const char* key, const std::vector<std::string>& values) {
    for (int i = 1;; ++i) {
        const std::string k = std::string(key) + "_" + std::to_string(i);
        if (i <= int(values.size())) config.set("car_picker", k, values[size_t(i - 1)]);
        else if (config.get("car_picker", k)) config.remove("car_picker", k);
        else break;
    }
}

// (Hidden audit: GT4R_CAR_AUDIT=<path> writes a TSV checking the displayed stock power
// (CarCatalog::display_ps) against the catalogued and showroom figures, once when the catalog is
// built. Only a named sample plus the first five cars: stats() builds a showroom car, so asking
// it for every car on the disc would be slow. list_hp is the picker row's figure ("—" when the
// car has no catalogued PS); panel_ps is the preview panel's, with its source.)
void car_audit(App& app, CarCatalog& catalog, const char* path) {
    auto lower = [](std::string s) {
        for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    };
    auto clean = [](std::string s) {
        for (char& ch : s)
            if (ch == '\t' || ch == '\n' || ch == '\r') ch = ' ';
        return s;
    };
    std::vector<std::pair<const CarCatalog::Car*, std::string>> sample;
    auto add = [&](const CarCatalog::Car* car, const char* why) {
        if (!car) return;
        for (auto& [seen, reason] : sample)
            if (seen == car) {
                reason += ";";
                reason += why;
                return;
            }
        sample.push_back({car, why});
    };
    const std::vector<CarCatalog::Car>& cars = catalog.cars();
    for (size_t i = 0; i < cars.size() && i < 5; ++i) add(&cars[i], "first5");
    auto first_matching = [&](auto&& match) -> const CarCatalog::Car* {
        for (const CarCatalog::Car& car : cars)
            if (match(lower(car.name), lower(car.label), lower(car.maker))) return &car;
        return nullptr;
    };
    auto has = [](const std::string& s, const char* part) { return s.find(part) != std::string::npos; };
    // The CLK-LM (the car whose list/panel figures disagreed), by name or label, any CLK as a fallback.
    const CarCatalog::Car* clk = first_matching([&](const std::string& n, const std::string& l, const std::string&) {
        return has(n, "clk-lm") || has(n, "clk lm") || has(l, "clk_lm") || has(l, "clk-lm");
    });
    if (!clk)
        clk = first_matching([&](const std::string& n, const std::string& l, const std::string&) { return has(n, "clk") || has(l, "clk"); });
    add(clk, "clk-lm");
    // A kei car, and the two 1886 cars (no catalogued PS: dash in the list, showroom figure in the panel).
    const CarCatalog::Car* kei = first_matching(
        [&](const std::string& n, const std::string& l, const std::string&) { return has(n, "cappuccino") || has(l, "cappuccino"); });
    if (!kei)
        kei = first_matching([&](const std::string& n, const std::string& l, const std::string& m) {
            return (has(n, "move") || has(l, "move")) && (has(m, "daihatsu") || has(l, "daihatsu"));
        });
    add(kei, "kei");
    add(first_matching([&](const std::string& n, const std::string& l, const std::string&) {
            return has(n, "motor carriage") || has(l, "carriage");
        }),
        "motor-carriage");
    add(first_matching([&](const std::string& n, const std::string& l, const std::string&) {
            return has(n, "patent motor") || has(l, "patent_motor");
        }),
        "patent-motor-wagen");
    // One of Spec II's PSP-patch cars, when this disc has them.
    add(first_matching([](const std::string&, const std::string& l, const std::string&) { return net::psp_patch_car(l); }), "psp-patch");

    const bool all = std::getenv("GT4R_CAR_AUDIT_ALL") != nullptr;
    if (all) {
        sample.clear();
        for (const CarCatalog::Car& car : cars) sample.push_back({&car, "all"});
    }
    // Model/icon/logo presence from the disc itself (the 3D preview renders car/menu/<model>;
    // the fallback picture is piece/car_mini/<label>.img).
    std::map<std::string, std::string> model_of;
    if (app.db())
        for (const db::CarEntry& e : app.db()->cars()) model_of[e.label] = e.model;
    auto exists = [&app](const std::string& path) { return app.vfs() && app.vfs()->exists(path); };
    std::string tsv = "label\tname\tmaker\tmaker_key\tyear\tcatalog_ps\tlist_hp\tpanel_ps\tpanel_hp\tpanel_ps_source\tstats_ps\tstats_hp\t"
                      "display_ps\tlayout\tcategory\tweight_kg\ttop_speed_kmh\ttorque_kgfm\tstats_weight_kg\tpaints\tpaint_names\t"
                      "paint_rgb\tmodel\tmodel_file\ticon_file\tmaker_logo\tsample_reason\n";
    for (const auto& [car, why] : sample) {
        const int display = catalog.display_ps(*car);
        const CarCatalog::Stats stats = catalog.stats(car->label);
        const float panel_ps = display > 0 ? float(display) : stats.power_ps;
        const char* source = car->catalog_ps > 0 ? "catalog" : display > 0 ? "showroom_fallback" : stats.power_ps > 0 ? "showroom_panel_only" : "none";
        const std::string list_hp = display > 0 ? std::to_string(int(std::lround(display * 0.98619f))) : "—";
        const std::vector<CarCatalog::Paint>& paints = catalog.paints(car->label);
        std::string paint_names, paint_rgb;
        int rgb_given = 0;
        for (size_t i = 0; i < paints.size(); ++i) {
            if (i) paint_names += "|";
            paint_names += clean(paints[i].name);
            if (paints[i].rgb != std::array<u8, 3>{}) ++rgb_given;
        }
        paint_rgb = std::to_string(rgb_given) + "/" + std::to_string(paints.size());
        const std::string model = model_of.count(car->label) ? model_of[car->label] : "";
        const bool model_file = !model.empty() && exists("car/menu/" + model);
        const bool icon_file = exists("piece/car_mini/" + car->label + ".img");
        std::string logo;
        for (const char* dir : {"piece/tuner_logo/", "piece/tuner_logo2/", "piece/maker_logo/", "image/piece/tuner_logo2/"})
            if (!car->maker_key.empty() && exists(std::string(dir) + car->maker_key + ".img")) { logo = std::string(dir) + car->maker_key + ".img"; break; }
        char tail[512];
        std::snprintf(tail, sizeof tail, "\t%d\t%d\t%s\t%.2f\t%d\t%s\t%.2f\t%d\t%d\t%s\t%d\t%d\t%.1f\t%.2f\t%.0f\t%zu\t",
                      car->year, car->catalog_ps, list_hp.c_str(), double(panel_ps),
                      int(std::lround(panel_ps * 0.98619f)), source, double(stats.power_ps),
                      int(std::lround(stats.power_ps * 0.98619f)), display, car->layout(), car->category,
                      car->weight_kg, double(stats.top_speed_kmh), double(stats.torque_kgfm),
                      double(stats.weight_kg), paints.size());
        tsv += clean(car->label) + "\t" + clean(car->name) + "\t" + clean(car->maker) + "\t" + clean(car->maker_key) + tail +
               paint_names + "\t" + paint_rgb + "\t" + clean(model) + "\t" + (model_file ? "1" : "0") + "\t" +
               (icon_file ? "1" : "0") + "\t" + logo + "\t" + why + "\n";
    }
    const bool wrote = gt3r::write_host_file(path, ByteSpan(reinterpret_cast<const u8*>(tsv.data()), tsv.size()));
    LOG_INFO("Car picker: car audit %s: %s (%zu sample cars of %zu)", wrote ? "written" : "FAILED", path, sample.size(), cars.size());
}
} // namespace

std::vector<std::string> picker_favorite_labels(const gt3r::IniDocument& config) { return config_list(config, "favorite"); }
std::vector<std::string> picker_unfavorite_labels(const gt3r::IniDocument& config) { return config_list(config, "unfavorite"); }

std::vector<std::string> merged_favorites(const gt3r::IniDocument& config, const std::vector<std::string>& base) {
    const std::vector<std::string> unmarked = picker_unfavorite_labels(config);
    const std::set<std::string> skip(unmarked.begin(), unmarked.end());
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const std::string& label : base)
        if (!skip.count(label) && seen.insert(label).second) out.push_back(label);
    for (const std::string& label : picker_favorite_labels(config))
        if (!skip.count(label) && seen.insert(label).second) out.push_back(label);
    return out;
}

struct CarCatalog::Impl {
    std::unique_ptr<menu::SaveEditor> editor; // (a new game's: its natives name the makers and the colors)
    std::map<std::string, int> paint_count;    // Prologue's: the database's count of each car's paints
    // The preview panel's figures (stats()): the disc's program and the showroom built on its database. The
    // catalog is kept only while this disc is open, so the database reference stays the app's own.
    std::unique_ptr<sim::Program> program;
    std::unique_ptr<sim::Showroom> showroom;
};

CarCatalog::~CarCatalog() = default;

menu::RuntimeConfig menus_config(App& app, const std::string& project) {
    menu::RuntimeConfig config;
    gt3r::Vfs* vfs = app.vfs();
    config.list = [vfs](const std::string& folder) { return vfs->list_dir(folder); };
    if (Disc* disc = app.disc()) {
        config.program_image = [disc] { return disc->program_image(); };
        config.region = disc->info().region, config.product = disc->info().product;
        config.specii = disc->info().specii;
    }
    if (const std::vector<std::string> languages = menu::project_languages(config.list, project); !languages.empty()) {
        config.language = languages[0];
        if (Disc* disc = app.disc(); disc && std::find(languages.begin(), languages.end(), disc->info().language) != languages.end())
            config.language = disc->info().language;
    }
    return config;
}

std::shared_ptr<CarCatalog> CarCatalog::of(App& app) {
    static const Disc* disc = nullptr;
    static u32 mods = 0; // (App::mods_generation: a mod installed or switched since, its cars in or out)
    static std::shared_ptr<CarCatalog> kept;
    if (kept && disc == app.disc() && mods == app.mods_generation()) return kept;
    kept.reset(), disc = app.disc(), mods = app.mods_generation();
    db::SpecDb* sdb = app.db();
    if (!sdb || !app.vfs()) throw FormatError("This disc's cars are not read yet.");
    std::shared_ptr<CarCatalog> c(new CarCatalog);
    c->impl_ = std::make_unique<Impl>();
    if (!sdb->prologue()) {
        gt3r::Vfs* vfs = app.vfs();
        c->impl_->editor = std::make_unique<menu::SaveEditor>([vfs](const std::string& path) { return vfs->read(path); }, menus_config(app, "boot"));
        c->impl_->editor->start(menu::GameState{});
        // (the database's American names where the menus' cannot be shown)
        std::map<std::string, std::string> american;
        for (const db::CarEntry& e : sdb->cars()) american[e.label] = e.name;
        for (const menu::SaveEditor::CarKind& k : c->impl_->editor->cars()) {
            Car car{k.label, k.name, k.maker, k.maker_key, k.year, k.price};
            if (!can_show(car.name)) {
                car.name = american[k.label].empty() ? k.label : american[k.label];
                for (char& ch : car.name)
                    if (ch == '`') ch = '\'';
            }
            if (car.maker == "None") car.maker.clear(); // the SILEIGHTY: the menus name no maker (not "None")
            if (!can_show(car.maker)) {
                car.maker = k.maker_key;
                if (!car.maker.empty()) car.maker[0] = char(std::toupper(static_cast<unsigned char>(car.maker[0])));
            }
            c->cars_.push_back(std::move(car));
        }
    } else {
        // Prologue's: the database's names in the disc's language as its menus show them (its American ones have gaps), no makers'
        // (its menus list the cars themselves).
        const std::string language = db::prologue_names_language(app.disc() ? app.disc()->info().region : std::string());
        const db::Table* names = sdb->table("CAR_NAME_" + language);
        const db::Strings* pool = sdb->strings(language + "_StrDB");
        for (const db::CarEntry& e : sdb->cars()) {
            Car k;
            k.label = e.label;
            if (names && pool)
                if (const ByteSpan row = names->row(e.id); row.size() >= 4) k.name = pool->at(rd32(row, 0));
            if (k.name.empty() || !can_show(k.name)) k.name = e.name.empty() || !can_show(e.name) ? e.label : e.name;
            for (char& ch : k.name)
                if (ch == '`') ch = '\'';
            c->impl_->paint_count[e.label] = int(e.paints);
            c->cars_.push_back(std::move(k));
        }
    }
    if (!sdb->prologue()) {
        // Each car's figures as sold (Car's fields), from its database rows: cheap table reads, once,
        // so the picker's filters can test every car without building showroom cars.
        for (Car& car : c->cars_) {
            try {
                const std::optional<db::CarParts> parts = db::car_parts(*sdb, car.label);
                if (!parts) continue;
                if (parts->car_row.size() > 0x11) car.category = parts->car_row[0x11] % 100;
                if (const auto e = db::Engine::read(db::part_row(*sdb, parts->part(db::PartTable::Engine)))) car.catalog_ps = e->catalog_ps;
                if (const auto ch = db::Chassis::read(db::part_row(*sdb, parts->part(db::PartTable::Chassis))))
                    car.weight_kg = ch->weight_kg, car.grip_front = ch->grip_front, car.grip_rear = ch->grip_rear,
                    car.front_weight_pct = ch->front_weight_pct;
                if (const auto d = db::Drivetrain::read(db::part_row(*sdb, parts->part(db::PartTable::Drivetrain)))) car.drivetrain = d->drive;
                if (const ByteSpan b = db::part_row(*sdb, parts->part(db::PartTable::Brake)); b.size() >= 5)
                    car.brake_front = b[3], car.brake_rear = b[4];
                if (const ByteSpan r = db::part_row(*sdb, parts->part(db::PartTable::RacingModify)); r.size() > 0x12)
                    car.downforce = r[0x0F] + r[0x12];
            } catch (const std::exception& e) {
                LOG_WARN("Car picker: the figures of %s: %s", car.label.c_str(), e.what());
            }
        }
    }
    c->paints_.resize(c->cars_.size()), c->paints_read_.assign(c->cars_.size(), false);
    c->stats_.resize(c->cars_.size()), c->stats_read_.assign(c->cars_.size(), false);
    if (!sdb->prologue() && app.disc()) {
        try {
            c->impl_->program = std::make_unique<sim::Program>(sim::Program::load(*app.disc()));
            if (c->impl_->program->known()) c->impl_->showroom = std::make_unique<sim::Showroom>(*sdb, *c->impl_->program);
        } catch (const std::exception& e) {
            LOG_WARN("Car picker: the preview figures: %s", e.what());
        }
    }
    // Cars with no catalogued PS: their showroom peak as the displayed figure everywhere
    // (display_ps), read once here so list rows and filters stay cheap field reads.
    if (c->impl_->showroom)
        for (Car& car : c->cars_)
            if (car.catalog_ps <= 0) car.fallback_ps = int(std::lround(c->stats(car.label).power_ps));
    if (const char* audit = std::getenv("GT4R_CAR_AUDIT"); audit && *audit) car_audit(app, *c, audit);
    kept = c;
    return kept;
}

const CarCatalog::Car* CarCatalog::find(const std::string& label) const {
    for (const Car& c : cars_)
        if (c.label == label) return &c;
    return nullptr;
}

int CarCatalog::display_ps(const std::string& label) const {
    const Car* c = find(label);
    return c ? display_ps(*c) : 0;
}

std::string CarCatalog::name(const std::string& label) const {
    const Car* c = find(label);
    return c ? c->name : label;
}

const std::vector<CarCatalog::Paint>& CarCatalog::paints(const std::string& label) {
    static const std::vector<Paint> one{{"Color 1", {}}};
    const Car* c = find(label);
    if (!c) return one;
    const size_t i = size_t(c - cars_.data());
    if (!paints_read_[i]) {
        paints_read_[i] = true;
        try {
            if (impl_->editor)
                for (const menu::SaveEditor::Paint& p : impl_->editor->paints(label)) paints_[i].push_back({p.name, {p.rgb[0], p.rgb[1], p.rgb[2]}});
        } catch (const std::exception& e) {
            LOG_WARN("Car picker: the colors of %s: %s", label.c_str(), e.what());
        }
        if (paints_[i].empty())
            if (const auto it = impl_->paint_count.find(label); it != impl_->paint_count.end()) paints_[i].resize(size_t(std::max(0, it->second)));
        if (paints_[i].empty()) paints_[i] = one;
        for (size_t k = 0; k < paints_[i].size(); ++k) {
            // Blank names too (the RUFs' paints are named " " on the disc): a row of spaces
            // is no name, so it gets the same "Color N" as an unnamed paint.
            const std::string& n = paints_[i][k].name;
            const bool blank = n.find_first_not_of(" \t") == std::string::npos;
            if (blank || !can_show(n)) paints_[i][k].name = "Color " + std::to_string(k + 1);
        }
    }
    return paints_[i];
}

CarCatalog::Stats CarCatalog::stats(const std::string& label) {
    const Car* c = find(label);
    if (!c) return {};
    const size_t i = size_t(c - cars_.data());
    if (!stats_read_[i]) {
        stats_read_[i] = true;
        if (impl_->showroom) {
            try {
                if (const std::optional<sim::ShowroomFigures> f = impl_->showroom->stock(label)) {
                    stats_[i].power_ps = std::max(0.0f, f->power.host());
                    stats_[i].top_speed_kmh = std::max(0.0f, f->top_speed.host() * 3.6f);
                    stats_[i].torque_kgfm = std::max(0.0f, f->torque.host());
                    stats_[i].weight_kg = std::max(0.0f, float(f->weight));
                    stats_[i].evaluation = std::clamp(f->evaluation.host(), 0.0f, 1.0f);
                }
            } catch (const std::exception& e) {
                LOG_WARN("Car picker: the figures of %s: %s", label.c_str(), e.what());
            }
        }
    }
    return stats_[i];
}

namespace {

const char* maker_country_of(const std::string& key) {
    static const std::map<std::string, const char*> kCountry = {
        {"ac", "GB"}, {"acura", "US"}, {"alfaromeo", "IT"}, {"alpine", "FR"}, {"amemiya", "JP"},
        {"amuse", "JP"}, {"asl", "JP"}, {"astonmartin", "GB"}, {"au_ford", "AU"}, {"audi", "DE"},
        {"autobianchi", "IT"}, {"bentley", "GB"}, {"blitz", "JP"}, {"bmw", "DE"}, {"bugatti", "FR"},
        {"buick", "US"}, {"cadillac", "US"}, {"callaway", "US"}, {"caterham", "GB"}, {"chaparral", "US"},
        {"chevrolet", "US"}, {"chrysler", "US"}, {"citroen", "FR"}, {"cizeta", "IT"}, {"daihatsu", "JP"},
        {"dmc", "US"}, {"dodge", "US"}, {"dome", "JP"}, {"eagle", "US"}, {"ferrari", "IT"}, {"fiat", "IT"},
        {"ford", "US"}, {"fpv", "AU"}, {"gillet", "BE"}, {"ginetta", "GB"}, {"hks", "JP"}, {"holden", "AU"},
        {"hommell", "FR"}, {"honda", "JP"}, {"hpa", "US"}, {"hyundai", "KR"}, {"infiniti", "JP"},
        {"isuzu", "JP"}, {"jaguar", "GB"}, {"jayleno", "US"}, {"jensen", "GB"}, {"lamborghini", "IT"},
        {"lancia", "IT"}, {"landrover", "GB"}, {"lexus", "JP"}, {"lister", "GB"}, {"lotus", "GB"},
        {"marcos", "GB"}, {"mazda", "JP"}, {"mercedes", "DE"}, {"mercury", "US"}, {"mg_mini", "GB"},
        {"mines", "JP"}, {"mini", "GB"}, {"mitsubishi", "JP"}, {"mugen", "JP"}, {"nike", "US"},
        {"nismo", "JP"}, {"nissan", "JP"}, {"nothing", ""}, {"opera", "JP"}, {"opel", "DE"},
        {"pagani", "IT"}, {"panoz", "US"}, {"pescarolo", "FR"}, {"peugeot", "FR"}, {"plymouth", "US"},
        {"polyphony", "JP"}, {"pontiac", "US"}, {"proto", "KR"}, {"renault", "FR"}, {"ruf", "DE"},
        {"saleen", "US"}, {"scion", "US"}, {"seat", "ES"}, {"shelby", "US"}, {"spoon", "JP"},
        {"spyker", "NL"}, {"subaru", "JP"}, {"suzuki", "JP"}, {"toms", "JP"}, {"tommykaira", "JP"},
        {"toyota", "JP"}, {"trd", "JP"}, {"trial", "JP"}, {"triumph", "GB"}, {"tvr", "GB"},
        {"vauxhall", "GB"}, {"volkswagen", "DE"}, {"volvo", "SE"},
    };
    const auto it = kCountry.find(key);
    return it == kCountry.end() ? "" : it->second;
}
// The country's flag on a maker's card, painted here (the disc has no flag pictures: piece/nation_bg
// holds the dealer's map backgrounds). 48 x 32 RGBA, each pixel 4 x 4 samples; empty for an unknown code.
std::vector<u8> paint_flag_rgba(const std::string& code) {
    using Rgb = std::array<u8, 3>;
    auto hex = [](u32 c) { return Rgb{u8(c >> 16), u8(c >> 8), u8(c)}; };
    const float W = 1.5f, H = 1.0f;
    // Union Jack in the box [0,w] x [0,h].
    auto union_jack = [&](float x, float y, float w, float h) -> Rgb {
        const float len = std::sqrt(w * w + h * h);
        const float d1 = std::fabs(x * h - y * w) / len, d2 = std::fabs(x * h - (h - y) * w) / len;
        const float cx = std::fabs(x - w / 2), cy = std::fabs(y - h / 2), k = h / 30; // (the flag's 30 units high)
        if (cx < 3 * k || cy < 3 * k) return hex(0xC8102E);
        if (cx < 5 * k || cy < 5 * k) return hex(0xFFFFFF);
        const float d = std::min(d1, d2);
        if (d < 1.3f * k) return hex(0xC8102E); // (the red saltire on its centre line: too small here to offset)
        if (d < 3 * k) return hex(0xFFFFFF);
        return hex(0x012169);
    };
    auto star = [](float x, float y, float cx, float cy, float r) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r; };
    std::function<Rgb(float, float)> at;
    if (code == "GB") at = [&](float x, float y) { return union_jack(x, y, W, H); };
    else if (code == "US") at = [&](float x, float y) {
        if (x < 0.76f * H && y < 7 * H / 13) {
            const float sx = std::fmod(x / (0.76f * H) * 6, 1.0f), sy = std::fmod(y / (7 * H / 13) * 5, 1.0f);
            return (sx - 0.5f) * (sx - 0.5f) + (sy - 0.5f) * (sy - 0.5f) < 0.06f ? hex(0xFFFFFF) : hex(0x3C3B6E);
        }
        return int(y / H * 13) % 2 ? hex(0xFFFFFF) : hex(0xB22234);
    };
    else if (code == "AU") at = [&](float x, float y) {
        if (x < W / 2 && y < H / 2) return union_jack(x, y, W / 2, H / 2);
        if (star(x, y, W / 4, 0.75f * H, 0.11f) || star(x, y, 1.12f, 0.2f, 0.05f) || star(x, y, 0.95f, 0.47f, 0.05f) ||
            star(x, y, 1.32f, 0.4f, 0.05f) || star(x, y, 1.12f, 0.82f, 0.06f))
            return hex(0xFFFFFF);
        return hex(0x012169);
    };
    else if (code == "JP") at = [&](float x, float y) { return star(x, y, W / 2, H / 2, 0.3f) ? hex(0xBC002D) : hex(0xFFFFFF); };
    else if (code == "KR") at = [&](float x, float y) {
        if (star(x, y, W / 2, H / 2, 0.25f)) {
            // The taeguk: red above, blue below, along an S of two small circles.
            if (star(x, y, W / 2 - 0.125f, H / 2, 0.125f)) return hex(0xCD2E3A);
            if (star(x, y, W / 2 + 0.125f, H / 2, 0.125f)) return hex(0x0047A0);
            return y < H / 2 ? hex(0xCD2E3A) : hex(0x0047A0);
        }
        for (const float cx : {0.27f, 1.23f})
            for (const float cy : {0.24f, 0.76f})
                if (std::fabs(x - cx) < 0.09f && std::fabs(y - cy) < 0.1f && int((y - cy + 0.1f) / 0.2f * 5) % 2 == 0) return hex(0x000000);
        return hex(0xFFFFFF);
    };
    else if (code == "SE") at = [&](float x, float y) {
        return (std::fabs(x - 0.56f) < 0.1f || std::fabs(y - H / 2) < 0.1f) ? hex(0xFECC00) : hex(0x006AA7);
    };
    else if (code == "ES") at = [&](float, float y) { return y > 0.25f && y < 0.75f ? hex(0xF1BF00) : hex(0xAA151B); };
    else {
        static const std::map<std::string, std::pair<bool, std::array<u32, 3>>> kBands = {
            {"DE", {false, {0x000000, 0xDD0000, 0xFFCE00}}}, {"NL", {false, {0xAE1C28, 0xFFFFFF, 0x21468B}}},
            {"FR", {true, {0x0055A4, 0xFFFFFF, 0xEF4135}}},  {"IT", {true, {0x009246, 0xFFFFFF, 0xCE2B37}}},
            {"BE", {true, {0x000000, 0xFDDA24, 0xEF3340}}},
        };
        const auto it = kBands.find(code);
        if (it == kBands.end()) return {};
        const auto [vertical, bands] = it->second;
        at = [&, vertical, bands](float x, float y) { return hex(bands[size_t(std::min(2, int((vertical ? x / W : y / H) * 3)))]); };
    }
    constexpr int kW = 48, kH = 32, kS = 4;
    std::vector<u8> rgba(size_t(kW * kH * 4), 255);
    for (int py = 0; py < kH; ++py)
        for (int px = 0; px < kW; ++px) {
            int sum[3] = {0, 0, 0};
            for (int sy = 0; sy < kS; ++sy)
                for (int sx = 0; sx < kS; ++sx) {
                    const Rgb c = at((px + (sx + 0.5f) / kS) / kW * W, (py + (sy + 0.5f) / kS) / kH * H);
                    for (int k = 0; k < 3; ++k) sum[k] += c[size_t(k)];
                }
            for (int k = 0; k < 3; ++k) rgba[size_t((py * kW + px) * 4 + k)] = u8(sum[k] / (kS * kS));
        }
    return rgba;
}
class CarPickerScreen : public Screen {
public:
    CarPickerScreen(std::shared_ptr<CarCatalog> cars, CarPickerOptions o, std::function<void(const PickedCar&)> chosen)
        : cars_(std::move(cars)), o_(std::move(o)), chosen_(std::move(chosen)) {
        build_makers();
        // GT3-style flow: start on the makers grid, the current car's maker highlighted.
        mode_ = Mode::Grid;
        if (const CarCatalog::Car* now = cars_->find(o_.now.label))
            for (size_t i = 0; i < makers_list_.size(); ++i)
                if (makers_list_[i].name == (now->maker.empty() ? std::string("Other") : now->maker)) grid_sel_ = int(i);
        if (o_.start_tab != 0) open_tab(o_.start_tab); // an old section, over the v1 makers layer
    }

    // The makers grid's cars: only the lobby's allowed cars, always. (Johan removed
    // the "Only cars this lobby allows" switch: cars that do not satisfy the limit
    // are never shown, in makers or any section.)
    void build_makers() {
        makers_.clear(), makers_list_.clear(), allowed_.clear();
        for (const CarCatalog::Car& c : cars_->cars())
            if (car_allowed(&c)) {
                makers_[c.maker.empty() ? std::string("Other") : c.maker].push_back(&c);
                allowed_.push_back(&c);
            }
        for (const auto& [name, cars] : makers_) {
            MakerInfo info;
            info.name = name;
            info.key = cars.empty() ? "" : cars.front()->maker_key;
            info.count = int(cars.size());
            info.country = country_of(info.key);
            makers_list_.push_back(info);
        }
        std::sort(makers_list_.begin(), makers_list_.end(), [](const MakerInfo& a, const MakerInfo& b) {
            return lower_name(a.name) < lower_name(b.name);
        });
        // GARAGE first (GT4 Revisited's makers section), when the page offers garage cars.
        if (o_.garage_chosen) makers_list_.insert(makers_list_.begin(), MakerInfo{"GARAGE", "", "", int(o_.garage.size())});
    }
    bool car_allowed(const CarCatalog::Car* c) const {
        if (o_.allowed && !o_.allowed(*c)) return false;
        if (o_.max_power_ps > 0) { // less or equal (<=): exactly at the limit is allowed and shown
            const int ps = cars_->display_ps(*c);
            if (ps <= 0 || ps > o_.max_power_ps) return false;
        }
        return true;
    }

    // Screen buttons stay visible when choosing cars (in Spec II they disappeared here):
    // the menu touch layout (L1/SEL/R1/START, D-pad, triangle/circle/square/cross) over
    // every choosing screen; only the on-screen keyboard replaces them while typing.
    gt3r::TouchLayout touch_layout() const override {
        return keys_.is_open() ? gt3r::TouchLayout::None : gt3r::TouchLayout::Menu;
    }

    void on_event(App&, const SDL_Event& e) override {
        pointer_.event(e);
        if (!typing_) return;
        if (e.type == SDL_EVENT_TEXT_INPUT) keys_.close(); // (a real keyboard types: ours is not needed)
        const gt3r::TextKeyboard::Result r = gt3r::text_field_event(e, typing_hp_ ? hp_query_ : query_, !keys_.is_open());
        if (r != gt3r::TextKeyboard::Result::None) typed_ = r;
    }

    void update(App& app, double) override {
        if (o_.keep_open && !o_.keep_open(app)) return app.pop();
        load_lists(app);
        if (typing_) return edit(app);
        if (!car_ && (mode_ == Mode::Grid || mode_ == Mode::MakerCars)) return update_gt3(app);
        if (!car_ && !typing_ && (app.menu().pressed(PadButton::L2) || app.menu().pressed(PadButton::R2))) {
            step_tab(app.menu().pressed(PadButton::R2) ? 1 : -1);
            if (done_) return app.pop();
            if (mode_ == Mode::Grid || mode_ == Mode::MakerCars) return;
        }
        // Visible scroll buttons beside the car lists (Android/touch: no wheel, and a drag
        // alone was not discoverable). A tap pages the list and brings the selection with it.
        for (const gt3r::PointerInput::Action& a : pointer_.take()) {
            if (a.kind != gt3r::PointerInput::Action::Kind::Click) continue;
            const gt3r::HitArea* hit = hits_.at(a.x, a.y);
            if (hit && hit->id == 100 && !car_) {
                open_tab(hit->arg);
                if (done_) return app.pop();
                if (mode_ == Mode::Grid || mode_ == Mode::MakerCars) return;
                continue;
            }
            if (!hit || (hit->id != 16 && hit->id != 17)) continue;
            build();
            const int count = int(rows_.rows.size());
            const int page = 16;
            rows_.selected = std::clamp(rows_.selected + (hit->id == 17 ? page : -page), 0, std::max(0, count - 1));
            while (rows_.selected < count && !rows_.rows[size_t(rows_.selected)].selectable()) ++rows_.selected;
            if (rows_.selected >= count) rows_.selected = std::max(0, count - 1);
            rows_.scroll.first = std::clamp(rows_.selected - 8, 0, std::max(0, count - 17));
        }
        build();
        rows_.update(app);
        if (go_) {
            const std::function<void()> go = std::exchange(go_, {});
            go();
            if (done_) return app.pop();
            rows_built_ = false;
            build();
        }
        if (app.menu().pressed(PadButton::Triangle)) {
            rows_built_ = false;
            if (car_) car_ = nullptr, rows_.selected = car_row_;
            else if (o_.return_on_back) return app.pop();
            else if (mode_ != Mode::Grid) mode_ = Mode::Grid, tab_ = 0, rows_.selected = maker_row_, rows_.scroll.first = 0;
            else return app.pop();
        }
    }

    // The v1 GT4 Revisited layer's backdrop (lobby_pickers render_groups gradient),
    // so the old sections opened over it look like the makers layer, not old Spec II.
    void v1_backdrop(Ui& ui) {
        const Color top{24, 28, 40}, bottom{8, 9, 12};
        for (int i = 0; i < 24; ++i) {
            const float t = (float(i) + 0.5f) / 24.0f;
            auto mix = [&](u8 a, u8 b) { return u8(float(a) + (float(b) - float(a)) * t + 0.5f); };
            const float y0 = 20 + (ui.height() - 36) * float(i) / 24.0f;
            ui.fill(0, y0, ui.width(), (ui.height() - 36) / 24.0f + 0.5f,
                    Color{mix(top.r, bottom.r), mix(top.g, bottom.g), mix(top.b, bottom.b)});
        }
    }
    void render(App& app, Ui& ui) override {
        load_lists(app);
        if (typing_ && keys_.is_open()) {
            if (o_.return_on_back) v1_backdrop(ui), ui.header("CAR SELECT", "Search cars");
            else page_header(app, ui, o_.title, "Search cars");
            keys_.draw(ui, typing_hp_ ? hp_query_ : query_);
            // The results follow the typing live; their count stays in view above the keyboard.
            ui.text(16, 24, std::to_string(list_.size()) + (list_.size() == 1 ? " car" : " cars"), colors::kAccent);
            return;
        }
        if (!car_ && mode_ == Mode::Grid) return render_grid(app, ui);
        if (!car_ && mode_ == Mode::MakerCars) return render_maker_cars(app, ui);
        if (!rows_built_) build();
        hits_.clear();
        if (o_.return_on_back) { // a section over the v1 makers layer: same look as that layer
            v1_backdrop(ui);
            ui.header("CAR SELECT", car_ ? car_->name : list_title_);
        } else
            page_header(app, ui, o_.title, car_ ? car_->name : mode_ == Mode::Makers ? std::string("Makers") : list_title_);
        // The tab bar stays on every list (not on a car's colors), so L2/R2 always show where they lead.
        top_ = car_ ? 28 : 50;
        if (!car_) draw_tabs(ui, tab_);
        if (o_.return_on_back) { // list card like the makers tiles: dark fill, outline
            ui.fill_round(14, top_ - 4, 398, 17 * 17 + 9, 6, Color{30, 33, 44, 230});
            ui.frame_round(14, top_ - 4, 398, 17 * 17 + 9, 6, 1, colors::kOutline);
        }
        rows_.render(ui, {20, top_, 386, 17 * 17 + 1}); // 17 rows: the last row ends above the footer, fully seen
        const CarCatalog::Car* shown = car_;
        if (!shown) shown = highlighted();
        if (shown) draw_panel(app, ui, shown);
        std::string hint = rows_.hint();
        if (typing_) hint = typing_hp_ ? "Type your max HP, Enter when done" : "Type to search, Enter when done";
        ui.footer(hint + (hint.empty() ? "" : "  ") + "{Triangle}: back");
    }

private:
    enum class Mode { Makers, List, Find, Grid, MakerCars };
    struct Logo {
        SDL_Texture* texture = nullptr;
        int w = 0, h = 0;
        bool tried = false;
    };

    static constexpr const char* kEvery = "Every car (A to Z)";
    static constexpr int kFindRows = 8; // search, ranking, max power, custom HP, drivetrain, race cars, clear, count heading
    static constexpr const char* kFastest = "Fastest cars";
    static constexpr const char* kRally = "Rally cars";
    static constexpr const char* kGarage = "Garage";

    // ---- GT3-style car select: makers grid -> maker's cars (big 3D car, paint, stats,
    // thumbnail strip rendered from the real 3D models, never the 50x30 disc pictures).
    static const char* country_of(const std::string& key) { return maker_country_of(key); }
    static std::string lower_name(std::string s) {
        for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    }
    static bool car_name_less(const CarCatalog::Car* a, const CarCatalog::Car* b) {
        // Case-insensitive compare in place: no two string copies per comparison while sorting.
        const std::string& an = a->name;
        const std::string& bn = b->name;
        const size_t n = std::min(an.size(), bn.size());
        for (size_t i = 0; i < n; ++i) {
            const int ca = std::tolower(static_cast<unsigned char>(an[i]));
            const int cb = std::tolower(static_cast<unsigned char>(bn[i]));
            if (ca != cb) return ca < cb;
        }
        return an.size() != bn.size() ? an.size() < bn.size() : a->label < b->label;
    }
    static std::vector<u8> paint_flag(const std::string& code) { return paint_flag_rgba(code); }
    Logo& flag(App& app, const std::string& code) {
        Logo& l = flags_[code];
        if (l.tried) return l;
        l.tried = true;
        const std::vector<u8> rgba = paint_flag(code);
        if (rgba.empty()) return l;
        l.texture = SDL_CreateTexture(app.renderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, 48, 32);
        if (!l.texture) return l;
        SDL_UpdateTexture(l.texture, nullptr, rgba.data(), 48 * 4);
        SDL_SetTextureScaleMode(l.texture, SDL_SCALEMODE_LINEAR);
        l.w = 48, l.h = 32;
        return l;
    }

    // The maker's logo picture from the disc (piece/tuner_logo/<key>.img, the dealer logo),
    // decoded once and kept; null when the disc has none (the card shows the name instead).
    Logo& logo(App& app, const std::string& key) {
        Logo& l = logos_[key];
        if (l.tried) return l;
        if (logo_budget_ <= 0) return l; // a few decodes a frame; the name shows until its turn
        --logo_budget_;
        l.tried = true;
        if (key.empty() || !app.vfs()) return l;
        for (const char* dir : {"piece/tuner_logo/", "piece/tuner_logo2/", "piece/maker_logo/"}) {
            try {
                const std::optional<Bytes> data = app.vfs()->read(std::string(dir) + key + ".img");
                if (!data || !gt3r::Tex1::is_tex1(*data)) continue;
                const gt3r::Tex1 set = gt3r::Tex1::parse(*data);
                if (set.textures.empty()) continue;
                gt3r::GsMemory gs;
                set.upload(*data, gs);
                const gt3r::Tex1::Image img = set.decode(gs, 0);
                if (!img.width || !img.height) continue;
                l.texture = SDL_CreateTexture(app.renderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                              int(img.width), int(img.height));
                if (!l.texture) return l;
                SDL_UpdateTexture(l.texture, nullptr, img.rgba.data(), int(img.width) * 4);
                SDL_SetTextureBlendMode(l.texture, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(l.texture, SDL_SCALEMODE_LINEAR);
                l.w = int(img.layout_width()), l.h = int(img.layout_height());
                return l;
            } catch (const std::exception&) {
            }
        }
        return l;
    }
    void open_maker(const std::string& name) {
        if (name == "GARAGE") { tab_ = 6; return open_tab(6); }
        open_list(name); // list_ = the maker's cars by name; mode_ set below
        mode_ = Mode::MakerCars;
        gt3_index_ = 0;
        for (size_t i = 0; i < list_.size(); ++i)
            if (list_[i]->label == o_.now.label) gt3_index_ = int(i);
        gt3_paint_reset();
    }
    void gt3_paint_reset() {
        if (list_.empty()) return;
        const CarCatalog::Car* c = list_[size_t(gt3_index_)];
        const int n = int(cars_->paints(c->label).size());
        const int paint = c->label == o_.now.label ? o_.now.paint : recent_paint(c->label);
        gt3_paint_ = std::clamp(paint, 0, std::max(0, n - 1));
    }
    void gt3_step(int d) {
        if (list_.empty()) return;
        gt3_index_ = std::clamp(gt3_index_ + d, 0, int(list_.size()) - 1);
        gt3_paint_reset();
    }
    void gt3_choose() {
        if (list_.empty() || !car_allowed(list_[size_t(gt3_index_)])) return;
        const PickedCar picked{list_[size_t(gt3_index_)]->label, o_.colors ? gt3_paint_ : 0};
        record_recent(picked);
        chosen_(picked);
        done_ = true;
    }
    // Tabs over the GT3 screens: the old lists stay one press away, nothing is lost.
    struct Tab {
        const char* label;
        int id; // 0 makers grid, 1 find, 2 fastest, 3 favorites, 4 recent, 5 every car, 6 garage, 7 rally
    };
    static constexpr Tab kTabs[] = {{"Makers", 0}, {"Garage", 6}, {"Find a car", 1}, {"Fastest", 2},
                                    {"Rally", 7}, {"Favorites", 3}, {"Recent", 4}, {"Every car", 5}};
    // The tabs this picker shows: Garage only when the page that opened it offers garage cars.
    std::vector<Tab> tabs() const {
        std::vector<Tab> out;
        for (const Tab& t : kTabs)
            if (t.id != 6 || o_.garage_chosen) out.push_back(t);
        return out;
    }
    // L2/R2: the tab before or after the current one, wrapping.
    void step_tab(int by) {
        const std::vector<Tab> t = tabs();
        int at = 0;
        for (int i = 0; i < int(t.size()); ++i)
            if (t[size_t(i)].id == tab_) at = i;
        open_tab(t[size_t((at + by + int(t.size())) % int(t.size()))].id);
    }
    void open_tab(int id) {
        tab_ = id;
        if (!lists_loaded_) { pending_tab_ = id; return; } // favorites/recent not loaded yet: open after load_lists
        if (id == 6) {
            open_list(kGarage);
            rows_.selected = 0, rows_.scroll.first = 0;
            return;
        }
        if (id == 0) {
            if (o_.return_on_back) { done_ = true; return; } // back to the v1 makers layer
            mode_ = Mode::Grid;
            return;
        }
        if (id == 1) {
            mode_ = Mode::Find, list_title_ = "Find a car", refresh_find(), rows_.selected = 0, rows_.scroll.first = 0;
            return;
        }
        open_list(id == 2 ? kFastest : id == 7 ? kRally : id == 3 ? "Favorites" : id == 4 ? "Recent cars" : kEvery);
        rows_.selected = 0, rows_.scroll.first = 0;
    }
    void draw_tabs(Ui& ui, int active) {
        if (o_.return_on_back) { // compact tabs exactly like the v1 makers grid (lobby_pickers)
            float x = 12;
            for (const Tab& t : tabs()) {
                const float w = Ui::text_width(t.label) + 10;
                const bool on = t.id == active;
                ui.fill_round(x, 24, w, 18, 4, on ? colors::kHighlight : Color{30, 33, 44, 230});
                if (on) ui.frame_round(x, 24, w, 18, 4, 1, colors::kAccent);
                ui.text_center_in(x, w, 29, t.label, on ? colors::kAccent : colors::kText);
                hits_.add({x, 24, w, 18}, 100, t.id);
                ui.touch_first({x, 24, w, 18});
                x += w + 3;
            }
            return;
        }
        float x = 20;
        for (const Tab& t : tabs()) {
            const float w = ui.tab_width(t.label);
            ui.tab(x, 24, 18, t.label, t.id == active, false);
            hits_.add({x, 24, w, 18}, 100, t.id);
            x += w + 4;
        }
    }
    void update_gt3(App& app) {
        const MenuInput& m = app.menu();
        // Pointer: hover focuses, click/tap acts (hits recorded by the last render).
        for (const gt3r::PointerInput::Action& a : pointer_.take()) {
            using Kind = gt3r::PointerInput::Action::Kind;
            if (a.kind == Kind::Back) {
                if (mode_ == Mode::MakerCars) mode_ = Mode::Grid;
                else app.pop();
                return;
            }
            if (a.kind == Kind::Wheel && mode_ == Mode::Grid) {
                grid_sel_ = std::clamp(grid_sel_ - int(a.wheel) * 4, 0, std::max(0, int(makers_list_.size()) - 1));
                continue;
            }
            if (a.kind == Kind::Wheel && mode_ == Mode::MakerCars) {
                gt3_step(a.wheel > 0 ? -1 : 1);
                continue;
            }
            // Touch drag scrolling (Android): drag the makers grid up/down, the paint column
            // up/down, or the thumbnail strip sideways; the content follows the finger.
            if (a.kind == Kind::Drag || a.kind == Kind::DragEnd) {
                if (mode_ == Mode::Grid) {
                    if (const int by = grid_drag_.feed(a, gt3r::UiRect{16, 50, 608, 272}, 68))
                        grid_sel_ = std::clamp(grid_sel_ - by * 4, 0, std::max(0, int(makers_list_.size()) - 1));
                } else if (!list_.empty() && a.sx < 160 && a.sy >= 82 && a.sy < 262) {
                    const int n = int(cars_->paints(list_[size_t(gt3_index_)]->label).size());
                    if (const int by = paint_drag_.feed(a, true, 30))
                        gt3_paint_ = std::clamp(gt3_paint_ - by, 0, std::max(0, n - 1));
                } else if (a.sy >= 266) {
                    const int steps = int(std::lround((a.sx - a.x) / 44.0f)); // finger left: next cars
                    if (steps != strip_drag_steps_) gt3_step(steps - strip_drag_steps_), strip_drag_steps_ = steps;
                    if (a.kind == Kind::DragEnd) strip_drag_steps_ = 0;
                }
                continue;
            }
            const gt3r::HitArea* hit = hits_.at(a.x, a.y);
            if (!hit) continue;
            if (a.kind == Kind::Hover) {
                if (hit->id == 1 && mode_ == Mode::Grid) grid_sel_ = hit->arg;
                if (hit->id == 2 && mode_ == Mode::MakerCars) gt3_index_ = hit->arg, gt3_paint_reset();
                if (hit->id == 3 && mode_ == Mode::MakerCars) gt3_paint_ = hit->arg;
            } else if (a.kind == Kind::Click) {
                if (hit->id == 100) open_tab(hit->arg);
                else if (hit->id == 1 && mode_ == Mode::Grid && hit->arg >= 0 &&
                         hit->arg < int(makers_list_.size())) {
                    grid_sel_ = hit->arg;
                    open_maker(makers_list_[size_t(grid_sel_)].name);
                } else if (hit->id == 2 && mode_ == Mode::MakerCars) {
                    if (hit->arg == gt3_index_) gt3_choose();
                    else gt3_index_ = hit->arg, gt3_paint_reset();
                } else if (hit->id == 3 && mode_ == Mode::MakerCars) gt3_paint_ = hit->arg;
                else if (hit->id == 4 && mode_ == Mode::MakerCars) gt3_choose();
                if (done_) return app.pop();
            }
        }
        if (m.pressed(PadButton::Triangle)) {
            if (mode_ == Mode::MakerCars) mode_ = Mode::Grid;
            else return app.pop();
            return;
        }
        // L2/R2 cycle the tabs (Makers -> Find -> Fastest -> Favorites -> Recent -> Every car).
        if (m.pressed(PadButton::L2) || m.pressed(PadButton::R2)) {
            step_tab(m.pressed(PadButton::R2) ? 1 : -1);
            if (done_) return app.pop();
            if (mode_ != Mode::Grid && mode_ != Mode::MakerCars) return;
        }
        if (mode_ == Mode::Grid) {
            const int n = int(makers_list_.size());
            if (!n) return; // a power limit can leave no maker: never clamp/index an empty grid
            grid_sel_ = std::clamp(grid_sel_, 0, n - 1);
            if (m.horizontal()) grid_sel_ = std::clamp(grid_sel_ + m.horizontal(), 0, n - 1);
            if (m.vertical()) grid_sel_ = std::clamp(grid_sel_ + m.vertical() * 4, 0, n - 1);
            if (m.pressed(PadButton::L1)) grid_sel_ = std::clamp(grid_sel_ - 16, 0, n - 1);
            if (m.pressed(PadButton::R1)) grid_sel_ = std::clamp(grid_sel_ + 16, 0, n - 1);
            if (m.pressed(PadButton::Cross) && n) open_maker(makers_list_[size_t(grid_sel_)].name);
            return;
        }
        // MakerCars
        if (m.horizontal()) gt3_step(m.horizontal());
        if (m.pressed(PadButton::L1)) gt3_step(-10);
        if (m.pressed(PadButton::R1)) gt3_step(10);
        if (m.vertical() && !list_.empty()) {
            const int n = int(cars_->paints(list_[size_t(gt3_index_)]->label).size());
            gt3_paint_ = std::clamp(gt3_paint_ + m.vertical(), 0, std::max(0, n - 1));
        }
        if (m.pressed(PadButton::Square) && !list_.empty()) toggle_favorite(list_[size_t(gt3_index_)]);
        if (m.pressed(PadButton::Cross)) {
            gt3_choose();
            if (done_) return app.pop();
        }
    }
    void render_grid(App& app, Ui& ui) {
        logo_budget_ = 4;
        grid_sel_ = std::clamp(grid_sel_, 0, std::max(0, int(makers_list_.size()) - 1));
        hits_.clear();
        page_header(app, ui, o_.title, "CAR SELECT");
        draw_tabs(ui, 0);
        const int cols = 4, rows_shown = 4;
        const float x0 = 16, y0 = 50, cw = (ui.width() - 32 - 12) / cols, ch = 64; // no arrow rail: grid uses the width
        const int sel_row = grid_sel_ / cols;
        grid_first_row_ = std::clamp(grid_first_row_, std::max(0, sel_row - rows_shown + 1), sel_row);
        for (int r = 0; r < rows_shown; ++r)
            for (int c = 0; c < cols; ++c) {
                const int i = (grid_first_row_ + r) * cols + c;
                if (i >= int(makers_list_.size())) break;
                const MakerInfo& info = makers_list_[size_t(i)];
                const float x = x0 + c * (cw + 4), y = y0 + r * (ch + 4);
                const bool sel = i == grid_sel_;
                ui.fill_round(x, y, cw, ch, 5, sel ? colors::kHighlight : colors::kPanel);
                if (sel) ui.frame_round(x, y, cw, ch, 5, 1.5f, colors::kAccent);
                hits_.add({x, y, cw, ch}, 1, i);
                if (!info.country.empty()) {
                    // The country's flag top-left (its code where there is none to paint).
                    if (Logo& f = flag(app, info.country); f.texture) {
                        const SDL_FRect at{x + 7, y + 6, 18, 12}; // real flag, small, top-left
                        SDL_SetTextureAlphaMod(f.texture, sel ? 255 : 200);
                        SDL_RenderTexture(app.renderer(), f.texture, nullptr, &at);
                        ui.frame(at.x - 0.5f, at.y - 0.5f, at.w + 1, at.h + 1, colors::kOutline);
                    } else
                        ui.text(x + 6, y + 5, info.country, colors::kDim);
                }
                Logo& l = logo(app, info.key);
                if (l.texture && l.w > 0 && l.h > 0) {
                    const float max_w = cw - 16, max_h = 34;
                    const float scale = std::min(max_w / float(l.w), max_h / float(l.h));
                    const SDL_FRect at{x + (cw - l.w * scale) / 2, y + 6 + (max_h - l.h * scale) / 2,
                                       l.w * scale, l.h * scale};
                    SDL_RenderTexture(app.renderer(), l.texture, nullptr, &at);
                } else {
                    ui.text_center_in(x, cw, y + 16, Ui::clip(info.name, cw - 12), colors::kText);
                }
                const std::string sub = info.name + " - " + std::to_string(info.count) +
                                        (info.count == 1 ? " car" : " cars");
                ui.text_center_in(x, cw, y + ch - 16, Ui::clip(sub, cw - 8), sel ? colors::kAccent : colors::kDim);
            }
        ui.footer("{Arrows}: choose  {Cross}: its cars  drag: scroll  {L2}/{R2}: lists  {Triangle}: back");
        audit_step(app, ui);
    }
    void render_maker_cars(App& app, Ui& ui) {
        hits_.clear();
        page_header(app, ui, o_.title, "CAR SELECT");
        draw_tabs(ui, 0);
        if (list_.empty()) {
            ui.text(20, 60, "No cars here", colors::kDim);
            ui.footer("{Triangle}: makers");
            return;
        }
        gt3_index_ = std::clamp(gt3_index_, 0, int(list_.size()) - 1);
        const CarCatalog::Car* car = list_[size_t(gt3_index_)];
        const std::vector<CarCatalog::Paint>& paints = cars_->paints(car->label);
        gt3_paint_ = std::clamp(gt3_paint_, 0, std::max(0, int(paints.size()) - 1));
        // Maker + car name.
        Logo& l = logo(app, car->maker_key);
        float name_x = 20;
        if (l.texture && l.w > 0 && l.h > 0) {
            const float scale = std::min(90.0f / float(l.w), 26.0f / float(l.h));
            const SDL_FRect at{20, 46, l.w * scale, l.h * scale};
            SDL_RenderTexture(app.renderer(), l.texture, nullptr, &at);
            name_x = 20 + l.w * scale + 10;
        }
        // GT4 panel style: the car's name in yellow, maker/year/drive under it.
        ui.text_big(name_x, 46, Ui::clip(car->name, ui.width() - name_x - 90), 2, colors::kAccent);
        {
            std::string sub = car->maker.empty() ? std::string("Other") : car->maker;
            if (car->year > 0) sub += "  " + std::to_string(car->year);
            if (car->layout()[0]) sub += "  " + std::string(car->layout());
            if (car->race_car()) sub += "  Race car";
            if (is_favorite(car->label)) sub += "  Favorite *";
            ui.text(name_x, 66, Ui::clip(sub, ui.width() - name_x - 90), colors::kDim);
        }
        ui.text_right(ui.width() - 20, 50,
                      std::to_string(gt3_index_ + 1) + " / " + std::to_string(list_.size()), colors::kAccent);
        // Paint, GT3-style: a VERTICAL column of swatches on the left, Up/Down (or the ^/v
        // a tap or a finger drag) changes color. No arrow buttons: touch is fixed (v3). Each row is spaced well apart:
        // swatch, a clear gap, then the color's name beside it, the chosen row highlighted.
        ui.fill_round(20, 82, 136, 176, 5, colors::kPanel);
        ui.text(28, 88, "Paint " + std::to_string(gt3_paint_ + 1) + "/" + std::to_string(paints.size()), colors::kDim);
        const int shown_paints = std::min(int(paints.size()), 5);
        const int paint_first = std::clamp(gt3_paint_ - 2, 0, std::max(0, int(paints.size()) - shown_paints));
        for (int i = 0; i < shown_paints; ++i) {
            const int pi = paint_first + i;
            const float y = 108 + i * 30; // 30 apart: rows never crowd each other
            const bool sel = pi == gt3_paint_;
            if (sel) ui.fill_round(24, y - 4, 128, 28, 4, colors::kHighlight);
            const auto& rgb = paints[size_t(pi)].rgb;
            const bool given = rgb != std::array<u8, 3>{};
            ui.fill_round(28, y, 26, 20, 3, given ? Color{rgb[0], rgb[1], rgb[2]} : colors::kDim);
            ui.frame_round(28, y, 26, 20, 3, sel ? 1.5f : 1.0f, sel ? colors::kAccent : colors::kOutline);
            // The name, a clear 10 units right of its swatch, up to two lines.
            const std::vector<std::string> lines = Ui::wrap(paints[size_t(pi)].name, 82);
            for (size_t li = 0; li < lines.size() && li < 2; ++li)
                ui.text(64, y + (lines.size() > 1 ? 0 : 5) + float(li) * 12, lines[li],
                        sel ? colors::kText : colors::kDim);
            hits_.add({24, y - 4, 128, 28}, 3, pi);
            ui.touch_first({24, y - 4, 128, 28});
        }
        if (int(paints.size()) > shown_paints) { // thin scroll line for the paint column
            const float ty = 108, th = shown_paints * 30 - 10;
            ui.fill_round(150, ty, 3, th, 1.5f, colors::kBackground);
            const float thumb_h = std::max(14.0f, th * float(shown_paints) / float(paints.size()));
            const float thumb_y = ty + (th - thumb_h) * float(paint_first) / float(int(paints.size()) - shown_paints);
            ui.fill_round(150, thumb_y, 3, thumb_h, 1.5f, colors::kAccent);
        }
        // Big 3D car, center (real showroom model; neighbours preloaded for the strip).
        const SDL_FRect stage{164, 78, 286, 184};
        ui.fill_round(stage.x, stage.y, stage.w, stage.h, 6, colors::kBackground);
        ui.frame_round(stage.x, stage.y, stage.w, stage.h, 6, 1, colors::kOutline);
        // Stage + strip in ONE draw_grid frame below (two frames would clear each other).
        // Stats, right: the same figures everywhere (display_ps; showroom only as fallback).
        // Original Spec II information panel look (Johan asked for it back in v3).
        const float sx = 458, sw = ui.width() - sx - 20;
        ui.fill_round(sx, 82, sw, 176, 5, colors::kPanel);
        const CarCatalog::Stats stats = cars_->stats(car->label);
        const int catalog_ps = cars_->display_ps(*car);
        const float power_ps = catalog_ps > 0 ? float(catalog_ps) : stats.power_ps;
        float y = 90;
        auto stat = [&](const char* label, const std::string& value) {
            ui.text(sx + 8, y, label, colors::kDim);
            ui.text_right(sx + sw - 8, y, value, colors::kText);
            y += 14;
        };
        // GT4 information-panel style: Power and Top speed as full lines, then the rest.
        char buf[96];
        if (power_ps > 0) {
            std::snprintf(buf, sizeof buf, "Power: %d HP (%d PS)", int(std::lround(power_ps * 0.98619f)),
                          int(std::lround(power_ps)));
            ui.text_fit(sx + 8, y, buf, sw - 16, colors::kText), y += 14;
        }
        if (stats.top_speed_kmh > 0) {
            std::snprintf(buf, sizeof buf, "Top speed: %d km/h (%d mph)", int(std::lround(stats.top_speed_kmh)),
                          int(std::lround(stats.top_speed_kmh * 0.621371f)));
            ui.text_fit(sx + 8, y, buf, sw - 16, colors::kText), y += 14;
        }
        stat("Class", car->race_car() ? "Race car" : car->category == 2 ? "Tuning" : car->category == 3 ? "Concept" : "Normal");
        stat("Year", car->year > 0 ? std::to_string(car->year) : "-");
        stat("Drive", car->layout()[0] ? car->layout() : "-");
        if (stats.torque_kgfm > 0) {
            std::snprintf(buf, sizeof buf, "%.1f kgfm", double(stats.torque_kgfm));
            stat("Torque", buf);
        } else stat("Torque", "-");
        const float weight = stats.weight_kg > 0 ? stats.weight_kg : float(car->weight_kg);
        stat("Weight", weight > 0 ? std::to_string(int(std::lround(weight))) + " kg" : "-");
        draw_bars(ui, car, stats, sx + 8, y + 2, sw - 16);
        // Thumbnail strip: every thumb is the car's real 3D model rendered at strip size
        // (draw_grid), with a clean name plate under it while it loads or if it cannot.
        const int strip_n = 7;
        const float strip_y = 270, thumb_w = (ui.width() - 32 - (strip_n - 1) * 4) / strip_n, thumb_h = 52; // no < > arrows: strip uses the width, drag/tap
        const int first = std::clamp(gt3_index_ - strip_n / 2, 0, std::max(0, int(list_.size()) - strip_n));
        std::vector<CarPreview3D::Card> cards;
        for (int i = 0; i < strip_n; ++i) {
            const int idx = first + i;
            const float x = 16 + i * (thumb_w + 4);
            const bool sel = idx == gt3_index_;
            ui.fill_round(x, strip_y, thumb_w, thumb_h + 14, 4, sel ? colors::kHighlight : colors::kPanel);
            if (sel) ui.frame_round(x, strip_y, thumb_w, thumb_h + 14, 4, 1.5f, colors::kAccent);
            if (idx < int(list_.size())) {
                hits_.add({x, strip_y, thumb_w, thumb_h + 14}, 2, idx);
                cards.push_back({list_[size_t(idx)]->label, idx == gt3_index_ ? gt3_paint_ : 0,
                                 {x + 2, strip_y + 2, thumb_w - 4, thumb_h - 4}, false});
                ui.text_center_in(x, thumb_w, strip_y + thumb_h + 2,
                                  Ui::clip(list_[size_t(idx)]->name, thumb_w - 4),
                                  sel ? colors::kAccent : colors::kDim);
            }
        }
        cards.insert(cards.begin(), {car->label, gt3_paint_, stage, false, true}); // the addition: slow 360 spin
        preview_.draw_grid(app, cards);
        if (!cards.front().modeled)
            ui.text_center_in(stage.x, stage.w, stage.y + stage.h / 2, "Loading car...", colors::kDim);
        ui.footer(car_allowed(car) ? "{Left/Right}: car  {Up/Down}: paint  drag strip/paint: scroll  {Cross}: choose  {Triangle}: makers"
                                   : "Not allowed in this lobby  {Left/Right}: car  {Triangle}: makers");
        audit_step(app, ui);
    }
    // GT4R_GT3_AUDIT: render every allowed car through the strip's 3D path in batches and
    // record modeled/not; writes the TSV when done. Scripted checks only.
    void audit_step(App& app, Ui& ui) {
        if (!audit_started_) {
            audit_started_ = true;
            if (const char* path = std::getenv("GT4R_GT3_AUDIT"); path && *path) audit_path_ = path;
        }
        if (audit_path_.empty() || audit_at_ >= allowed_.size()) return;
        const size_t batch = std::min<size_t>(8, allowed_.size() - audit_at_);
        std::vector<CarPreview3D::Card> cards;
        for (size_t i = 0; i < batch; ++i)
            cards.push_back({allowed_[audit_at_ + i]->label, 0,
                             {20.0f + float(i) * 76.0f, 300.0f, 72.0f, 44.0f}, false});
        preview_.draw_grid(app, cards);
        bool all = true;
        for (const auto& c : cards) all = all && c.modeled;
        if (!all && ++audit_wait_ < 240) {
            ui.text(20, 290, "Audit: rendering cars " + std::to_string(audit_at_) + "/" +
                                 std::to_string(allowed_.size()),
                    colors::kAccent);
            return;
        }
        for (size_t i = 0; i < batch; ++i)
            audit_results_.push_back({allowed_[audit_at_ + i]->label, cards[i].modeled});
        audit_at_ += batch;
        audit_wait_ = 0;
        LOG_INFO("GT3 audit: %zu/%zu cars rendered", audit_at_, allowed_.size());
        if (audit_at_ >= allowed_.size()) {
            std::string tsv = "label\tmodel_rendered\n";
            int ok = 0;
            for (const auto& [label, modeled] : audit_results_) {
                tsv += label + "\t" + (modeled ? "1" : "0") + "\n";
                ok += modeled ? 1 : 0;
            }
            (void)gt3r::write_host_file(audit_path_,
                                        ByteSpan(reinterpret_cast<const u8*>(tsv.data()), tsv.size()));
            LOG_INFO("GT3 audit done: %d/%zu modeled", ok, audit_results_.size());
            audit_path_.clear();
        }
    }

    // The preview panel beside the list: the highlighted car's real 3D showroom model (the disc's
    // small picture while it loads), its figures, and estimated performance bars from its own data.
    void draw_panel(App& app, Ui& ui, const CarCatalog::Car* shown) {
        const float panel_x = 438, panel_w = std::max(120.0f, ui.width() - panel_x - 12);
        ui.fill_round(panel_x, top_, panel_w, 290, 6, o_.return_on_back ? Color{30, 33, 44, 230} : colors::kPanel); // ends above footer
        if (o_.return_on_back) ui.frame_round(panel_x, top_, panel_w, 290, 6, 1, colors::kOutline);
        preload_neighbors(app);
        const float pic_h = (panel_w - 16) * 0.6f; // the picture's 5:3 shape
        float y = top_ + 8;
        const int paint = car_ ? std::max(rows_.selected, 0) : shown->label == o_.now.label ? o_.now.paint : recent_paint(shown->label);
        std::vector<std::pair<std::string, int>> neighbors;
        if (!car_)
            for (int d : {-1, 1})
                if (const CarCatalog::Car* n = car_at(rows_.selected + d))
                    neighbors.push_back({n->label, n->label == o_.now.label ? o_.now.paint : 0});
        const bool modeled = preview_.draw(app, shown->label, paint, {panel_x + 8, y, panel_w - 16, pic_h}, neighbors);
        const bool pictured = modeled || picture(shown->label).draw_scaled(app, shown->label, panel_x + 8, y, pic_h) > 0;
        if (!pictured) ui.text(panel_x + 8, y + pic_h / 2 - 5, "No picture", colors::kDim);
        y += pic_h + 6;
        for (const std::string& line : Ui::wrap(shown->name, panel_w - 16)) ui.text(panel_x + 8, y, line, colors::kAccent), y += 12;
        std::string sub = shown->maker;
        if (shown->year > 0) sub += (sub.empty() ? "" : "  ") + std::to_string(shown->year);
        if (shown->layout()[0]) sub += (sub.empty() ? "" : "  ") + std::string(shown->layout());
        if (shown->race_car()) sub += (sub.empty() ? "" : "  ") + std::string("Race car");
        if (is_favorite(shown->label)) sub += (sub.empty() ? "" : "  ") + std::string("Favorite");
        if (!sub.empty()) ui.text(panel_x + 8, y + 1, Ui::clip(sub, panel_w - 16), colors::kDim), y += 14;
        CarCatalog::Stats stats = cars_->stats(shown->label);
        // The catalogued figure, as in the list (display_ps); the showroom peak only when the disc
        // catalogues none (the 1886 cars), so the panel still shows a figure for those.
        const int catalog_ps = cars_->display_ps(*shown);
        float power_ps = catalog_ps > 0 ? float(catalog_ps) : stats.power_ps;
        // A garage car: its own figures as built (tuned parts), not the stock car's.
        if (const CarPickerOptions::GarageCar* g = garage_shown(shown)) {
            if (g->power_ps > 0) power_ps = float(g->power_ps);
            if (g->weight_kg > 0) stats.weight_kg = float(g->weight_kg);
            if (g->top_speed_kmh > 0) stats.top_speed_kmh = g->top_speed_kmh;
        }
        char line[96];
        if (power_ps > 0) {
            std::snprintf(line, sizeof line, "Power: %d HP (%d PS)", int(std::lround(power_ps * 0.98619f)),
                          int(std::lround(power_ps)));
            ui.text_fit(panel_x + 8, y + 2, line, panel_w - 16, colors::kText), y += 14;
        }
        if (stats.top_speed_kmh > 0) {
            std::snprintf(line, sizeof line, "Top speed: %d km/h (%d mph)", int(std::lround(stats.top_speed_kmh)),
                          int(std::lround(stats.top_speed_kmh * 0.621371f)));
            ui.text_fit(panel_x + 8, y + 2, line, panel_w - 16, colors::kText), y += 14;
        }
        draw_bars(ui, shown, stats, panel_x + 8, y + 4, panel_w - 16, power_ps);
        if (car_ && rows_.selected >= 0) {
            const std::vector<CarCatalog::Paint>& p = cars_->paints(car_->label);
            if (rows_.selected < int(p.size()) && (p[size_t(rows_.selected)].rgb != std::array<u8, 3>{} || p[size_t(rows_.selected)].name.rfind("Color ", 0) != 0)) {
                const auto& rgb = p[size_t(rows_.selected)].rgb;
                ui.fill_round(panel_x + 8, top_ + 290 - 44, 120, 36, 4, Color{rgb[0], rgb[1], rgb[2]});
            }
        }
    }

    // Estimated performance bars, each 0..1 from the car's own disc data (no catalogue claims):
    //  Speed: the converter's estimated top speed, 140..360 km/h across the bar.
    //  Acceleration: power to weight (the displayed PS per tonne: catalogued, else the showroom
    //    peak, as the Power line above), log scale 40..1200 PS/t.
    //  Handling: chassis grip (per mille, 900..1080), lightness (1700..600 kg), front-weight
    //    balance (50% best) and default downforce (0..150), weighted 45/30/15/10.
    //  Braking: stock brake torque per wheel front+rear, per tonne of weight, 25..95.
    void draw_bars(Ui& ui, const CarCatalog::Car* car, const CarCatalog::Stats& stats, float x, float y, float w, float shown_ps = -1) {
        const float weight = stats.weight_kg > 0 ? stats.weight_kg : float(car->weight_kg);
        auto clamp01 = [](float v) { return std::clamp(v, 0.0f, 1.0f); };
        float speed = stats.top_speed_kmh > 0 ? clamp01((stats.top_speed_kmh - 140.0f) / 220.0f) : -1;
        const int catalog_ps = cars_->display_ps(*car);
        const float power_ps = shown_ps > 0 ? shown_ps : catalog_ps > 0 ? float(catalog_ps) : stats.power_ps;
        float accel = -1;
        if (power_ps > 0 && weight > 0) {
            const float per_tonne = power_ps / (weight / 1000.0f);
            accel = clamp01(std::log(per_tonne / 40.0f) / std::log(1200.0f / 40.0f));
        }
        float handling = -1;
        if (car->grip_front > 0 && weight > 0) {
            const float grip = clamp01((float(car->grip_front + car->grip_rear) / 2.0f - 900.0f) / 180.0f);
            const float light = clamp01((1700.0f - weight) / 1100.0f);
            const float balance = car->front_weight_pct > 0 ? clamp01(1.0f - std::abs(float(car->front_weight_pct) - 50.0f) / 25.0f) : 0.5f;
            const float down = clamp01(float(car->downforce) / 150.0f);
            handling = 0.45f * grip + 0.30f * light + 0.15f * balance + 0.10f * down;
        }
        float braking = -1;
        if (car->brake_front + car->brake_rear > 0 && weight > 0)
            braking = clamp01((float(car->brake_front + car->brake_rear) / (weight / 1000.0f) - 25.0f) / 70.0f);
        const struct {
            const char* name;
            float v;
        } bars[] = {{"Speed", speed}, {"Accel.", accel}, {"Handling", handling}, {"Braking", braking}};
        bool any = false;
        for (const auto& b : bars) any = any || b.v >= 0;
        if (!any) return;
        ui.text(x, y, "Performance (estimated)", colors::kDim), y += 13;
        for (const auto& b : bars) {
            if (b.v < 0) continue;
            ui.text(x, y, b.name, colors::kText);
            ui.bar(x + 52, y + 2, w - 52, 6, b.v, colors::kAccent);
            y += 12;
        }
    }

    // The preview pictures kept while the picker is open (the highlighted car's and its neighbours').
    CarIcon& picture(const std::string& label) {
        auto it = pictures_.find(label);
        if (it == pictures_.end()) {
            if (pictures_.size() >= 64) pictures_.clear();
            it = pictures_.emplace(label, std::make_unique<CarIcon>()).first;
        }
        return *it->second;
    }
    void preload_neighbors(App& app) {
        if (car_) return;
        // Pictures only, the two neighbours: stats() builds a showroom car, so it is read
        // for the highlighted car alone (draw_panel), never for five cars while scrolling.
        for (int d : {-1, 0, 1})
            if (const CarCatalog::Car* c = car_at(rows_.selected + d)) picture(c->label).preload(app, c->label);
    }
    // The car a row shows (a list row, or a Find result row), null for control/heading rows.
    const CarCatalog::Car* car_at(int row) const {
        if (car_ || mode_ == Mode::Makers) return nullptr;
        const int i = mode_ == Mode::Find ? row - kFindRows : row;
        return i >= 0 && i < int(list_.size()) ? list_[size_t(i)] : nullptr;
    }
    // The highlighted garage car, when the Garage or Favorites list shows `c` there:
    // its figures as built (tuned), never the stock car's (Johan's garage bug).
    const CarPickerOptions::GarageCar* garage_shown(const CarCatalog::Car* c) const {
        if ((list_title_ != kGarage && list_title_ != "Favorites") || car_ || mode_ != Mode::List) return nullptr;
        const int i = rows_.selected;
        if (i < 0 || i >= int(list_.size()) || i >= int(garage_at_.size()) || list_[size_t(i)] != c) return nullptr;
        return &o_.garage[size_t(garage_at_[size_t(i)])];
    }
    const CarCatalog::Car* highlighted() const {
        if (const CarCatalog::Car* c = car_at(rows_.selected)) return c;
        return list_.empty() || mode_ == Mode::Makers ? nullptr : list_.front();
    }

    // ---- Favorites and recent cars (config [car_picker], car_picker.h).
    void load_lists(App& app) {
        if (lists_loaded_) return;
        lists_loaded_ = true;
        config_ = &app.config();
        app_ = &app;
        favorites_ = merged_favorites(app.config(), o_.favorites);
        garage_favorites_ = config_list(app.config(), "favorite_garage");
        for (const std::string& entry : config_list(app.config(), "recent")) {
            const size_t colon = entry.rfind(':');
            const std::string label = colon == std::string::npos ? entry : entry.substr(0, colon);
            const int paint = colon == std::string::npos ? 0 : std::atoi(entry.c_str() + colon + 1);
            if (cars_->find(label)) recent_.push_back({label, std::clamp(paint, 0, 127)});
        }
        // A section asked for before the lists loaded (directly from the makers
        // layer) opens now, with favorites/recent/garage favorites present.
        if (pending_tab_ >= 0) open_tab(std::exchange(pending_tab_, -1));
    }
    bool is_favorite(const std::string& label) const {
        return std::find(favorites_.begin(), favorites_.end(), label) != favorites_.end();
    }
    int recent_paint(const std::string& label) const {
        for (const PickedCar& r : recent_)
            if (r.label == label) return r.paint;
        return 0;
    }
    // A garage car's favorite key: "label:paint:slot" (config [car_picker] favorite_garage).
    std::string garage_key(int at) const {
        const CarPickerOptions::GarageCar& g = o_.garage[size_t(at)];
        return g.label + ":" + std::to_string(g.paint) + ":" + std::to_string(g.slot);
    }
    bool is_garage_favorite(int at) const {
        return std::find(garage_favorites_.begin(), garage_favorites_.end(), garage_key(at)) != garage_favorites_.end();
    }
    void toggle_garage_favorite(int at) {
        if (!config_ || !app_) return;
        const std::string key = garage_key(at);
        const auto it = std::find(garage_favorites_.begin(), garage_favorites_.end(), key);
        if (it != garage_favorites_.end()) garage_favorites_.erase(it);
        else garage_favorites_.push_back(key);
        config_list_set(*config_, "favorite_garage", garage_favorites_);
        app_->save_config();
        if (mode_ == Mode::List && (list_title_ == "Favorites" || list_title_ == kGarage)) {
            const int sel = rows_.selected, first = rows_.scroll.first;
            open_list(list_title_);
            rows_.selected = sel, rows_.scroll.first = first;
        }
    }
    void toggle_favorite(const CarCatalog::Car* c) {
        if (!config_ || !app_) return;
        std::vector<std::string> marked = picker_favorite_labels(*config_);
        std::vector<std::string> unmarked = picker_unfavorite_labels(*config_);
        auto drop = [](std::vector<std::string>& v, const std::string& s) { v.erase(std::remove(v.begin(), v.end(), s), v.end()); };
        if (is_favorite(c->label)) {
            drop(marked, c->label);
            if (std::find(o_.favorites.begin(), o_.favorites.end(), c->label) != o_.favorites.end() &&
                std::find(unmarked.begin(), unmarked.end(), c->label) == unmarked.end())
                unmarked.push_back(c->label); // a saved-game favorite, unmarked here (the save is not written)
        } else {
            drop(unmarked, c->label);
            if (std::find(marked.begin(), marked.end(), c->label) == marked.end()) marked.push_back(c->label);
        }
        config_list_set(*config_, "favorite", marked);
        config_list_set(*config_, "unfavorite", unmarked);
        app_->save_config();
        favorites_ = merged_favorites(*config_, o_.favorites);
        if (mode_ == Mode::List && list_title_ == "Favorites") open_list("Favorites");
    }
    void record_recent(const PickedCar& picked) {
        if (!config_ || !app_) return;
        recent_.erase(std::remove_if(recent_.begin(), recent_.end(), [&](const PickedCar& r) { return r.label == picked.label; }),
                      recent_.end());
        recent_.insert(recent_.begin(), picked);
        if (recent_.size() > 12) recent_.resize(12);
        std::vector<std::string> entries;
        for (const PickedCar& r : recent_) entries.push_back(r.label + ":" + std::to_string(r.paint));
        config_list_set(*config_, "recent", entries);
        app_->save_config();
    }

    // ---- Search and filters.
    static std::string lower(std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    bool matches(const CarCatalog::Car& c) const {
        const int power_ps = cars_->display_ps(c); // the displayed figure, as the list and panel show it
        if (max_hp_ > 0 && (power_ps <= 0 || power_ps * 0.98619f > float(max_hp_) + 0.5f)) return false;
        if (drivetrain_ >= 0 && c.drivetrain != drivetrain_) return false;
        if (race_only_ && !c.race_car()) return false;
        if (!query_.empty()) {
            const std::string& q = lower_query_; // lowered once in refresh_find, not per car
            if (lower(c.name).find(q) == std::string::npos && lower(c.maker).find(q) == std::string::npos &&
                lower(c.label).find(q) == std::string::npos)
                return false;
        }
        return true;
    }
    bool filters_active() const { return !query_.empty() || max_hp_ > 0 || drivetrain_ >= 0 || race_only_; }
    // Estimated top speeds (the converter figure the preview panel shows), read once for every
    // allowed car the first time a speed sort is asked for; stats() caches per car after that.
    float speed_of(const CarCatalog::Car* c) {
        const auto it = speeds_.find(c->label);
        if (it != speeds_.end()) return it->second;
        const float v = cars_->stats(c->label).top_speed_kmh;
        speeds_[c->label] = v;
        return v;
    }
    void ensure_speeds() {
        if (speeds_ready_) return;
        speeds_ready_ = true;
        const auto t0 = std::chrono::steady_clock::now();
        for (const CarCatalog::Car* c : allowed_) (void)speed_of(c);
        const long ms = long(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
        LOG_INFO("Car picker: top speeds for %zu cars read in %ld ms", allowed_.size(), ms);
        if (const char* audit = std::getenv("GT4R_SORT_AUDIT"); audit && *audit) {
            std::vector<const CarCatalog::Car*> all = allowed_;
            sort_by_speed(all, true);
            std::string tsv = "rank\tname\tmaker\ttop_speed_kmh\thp\tlabel\n";
            auto row = [&](size_t rank, const CarCatalog::Car* c) {
                char buf[512];
                std::snprintf(buf, sizeof buf, "%zu\t%s\t%s\t%d\t%d\t%s\n", rank, c->name.c_str(), c->maker.c_str(),
                              int(std::lround(speed_of(c))), int(std::lround(cars_->display_ps(*c) * 0.98619f)), c->label.c_str());
                tsv += buf;
            };
            for (size_t i = 0; i < all.size() && i < 10; ++i) row(i + 1, all[i]);
            tsv += "...\n";
            for (size_t i = all.size() > 10 ? all.size() - 10 : 0; i < all.size(); ++i) row(i + 1, all[i]);
            (void)gt3r::write_host_file(audit, ByteSpan(reinterpret_cast<const u8*>(tsv.data()), tsv.size()));
        }
    }
    // Fastest first (or slowest first): estimated top speed, HP breaks ties, name last so the
    // order is stable. Cars with no estimated speed (0) go last either way.
    void sort_by_speed(std::vector<const CarCatalog::Car*>& v, bool fastest_first) {
        ensure_speeds();
        std::stable_sort(v.begin(), v.end(), [&](const CarCatalog::Car* a, const CarCatalog::Car* b) {
            const float sa = speed_of(a), sb = speed_of(b);
            if ((sa > 0) != (sb > 0)) return sa > 0;
            if (sa != sb) return fastest_first ? sa > sb : sa < sb;
            const int ha = cars_->display_ps(*a), hb = cars_->display_ps(*b);
            if (ha != hb) return fastest_first ? ha > hb : ha < hb;
            return a->name < b->name;
        });
    }
    bool speed_sorted() const { return sort_ == 3 || sort_ == 4 || list_title_ == kFastest; } // ranking by top speed
    void refresh_find() {
        lower_query_ = lower(query_);
        list_.clear();
        for (const CarCatalog::Car* c : allowed_)
            if (matches(*c)) list_.push_back(c);
        // Ranking filter: the user chooses HP or top speed (sort_: 1/2 HP, 3/4 top speed).
        if (sort_ == 1 || sort_ == 2) {
            const bool highest_first = sort_ == 1;
            std::stable_sort(list_.begin(), list_.end(), [&](const CarCatalog::Car* a, const CarCatalog::Car* b) {
                const int ha = cars_->display_ps(*a), hb = cars_->display_ps(*b);
                if ((ha > 0) != (hb > 0)) return ha > 0; // no figure: last either way
                if (ha != hb) return highest_first ? ha > hb : ha < hb;
                return car_name_less(a, b);
            });
        } else if (sort_ == 3 || sort_ == 4) sort_by_speed(list_, sort_ == 3);
        else std::stable_sort(list_.begin(), list_.end(), car_name_less);
    }
    // The game's keyboard on touch (as in the lobby): a controller that calls itself a
    // keyboard must not keep it from opening on a phone.
    bool game_keyboard() const { return !Ui::prompts_keyboard() || (app_ && app_->touch_ui()); }
    void ask_search() {
        typing_ = true, typing_hp_ = false, typing_started_ = false, typed_ = gt3r::TextKeyboard::Result::None;
        if (game_keyboard()) keys_.open("Search cars", "Search", false);
    }
    // Custom HP input in the max HP filter: type your own HP number (digit keypad).
    void ask_custom_hp() {
        typing_ = true, typing_hp_ = true, typing_started_ = false, typed_ = gt3r::TextKeyboard::Result::None;
        hp_backup_ = max_hp_; // Cancel puts the old limit back (typing applies live)
        hp_query_ = max_hp_ > 0 ? std::to_string(max_hp_) : std::string();
        if (game_keyboard()) keys_.open("Custom max HP", "Max HP", false, gt3r::TextKeyboard::Layout::Number);
    }
    void edit(App& app) {
        if (!typing_started_) {
            typing_started_ = true;
            window_ = SDL_GetRenderWindow(app.renderer());
            // With the game's keyboard open the system's stays closed (it covered the
            // game's keyboard and the field); a real keyboard still types.
            gt3r::start_text_input(window_, keys_.is_open());
            return; // (the press that opened it is not its first key)
        }
        gt3r::TextKeyboard::Result r = std::exchange(typed_, gt3r::TextKeyboard::Result::None);
        if (keys_.is_open())
            // The pointer actions: taps on the keys. (This passed {} before, so on touch
            // the keyboard could not be typed on at all: no taps, and the screen buttons
            // are hidden while it is open.)
            if (const gt3r::TextKeyboard::Result pressed = keys_.update(app.menu(), pointer_.take(), typing_hp_ ? hp_query_ : query_); pressed != gt3r::TextKeyboard::Result::None)
                r = pressed;
        if (typing_hp_) { // the custom HP follows the typing (digits only)
            std::string digits;
            for (const char ch : hp_query_)
                if (ch >= '0' && ch <= '9' && digits.size() < 5) digits += ch;
            hp_query_ = digits;
            max_hp_ = digits.empty() ? 0 : std::clamp(std::atoi(digits.c_str()), 0, 9999);
        }
        refresh_find(); // results follow the typing
        if (r == gt3r::TextKeyboard::Result::None) return;
        typing_ = false;
        keys_.close();
        gt3r::stop_text_input(window_), window_ = nullptr;
        if (r == gt3r::TextKeyboard::Result::Cancel && !typing_hp_) query_.clear(), refresh_find();
        if (r == gt3r::TextKeyboard::Result::Cancel && typing_hp_) max_hp_ = hp_backup_, refresh_find();
        typing_hp_ = false;
        rows_.selected = list_.empty() ? 0 : kFindRows;
        rows_.scroll.first = 0;
    }

    void open_list(const std::string& what) {
        mode_ = Mode::List;
        list_title_ = what;
        list_.clear();
        if (what == kFastest) {
            list_ = allowed_;
            sort_by_speed(list_, true);
        } else if (what == kRally) {
            // The disc marks no car as a rally car: its name or label says so (Rally Car, WRC, Pikes Peak).
            const auto rally = [](const CarCatalog::Car* c) {
                std::string t = c->name + " " + c->label;
                for (char& ch : t) ch = char(std::tolower((unsigned char)ch));
                return t.find("rally") != std::string::npos || t.find("wrc") != std::string::npos ||
                       t.find("pikes") != std::string::npos;
            };
            for (const CarCatalog::Car* c : allowed_)
                if (rally(c)) list_.push_back(c);
            std::sort(list_.begin(), list_.end(), car_name_less);
        } else if (what == kEvery) {
            list_ = allowed_;
            std::sort(list_.begin(), list_.end(), car_name_less);
        } else if (what == "Favorites") {
            garage_at_.clear();
            for (const std::string& label : favorites_)
                if (const CarCatalog::Car* c = cars_->find(label))
                    if (car_allowed(c)) list_.push_back(c), garage_at_.push_back(-1);
            // Favorite garage cars, as built (only where the page offers garage cars, and only those it lets race)
            if (o_.garage_chosen)
                for (size_t k = 0; k < o_.garage.size(); ++k)
                    if (is_garage_favorite(int(k)))
                        if (const CarCatalog::Car* c = cars_->find(o_.garage[k].label)) list_.push_back(c), garage_at_.push_back(int(k));
        } else if (what == kGarage) {
            garage_at_.clear();
            for (size_t k = 0; k < o_.garage.size(); ++k)
                if (const CarCatalog::Car* c = cars_->find(o_.garage[k].label)) list_.push_back(c), garage_at_.push_back(int(k));
        } else if (what == "Recent cars") {
            for (const PickedCar& r : recent_)
                if (const CarCatalog::Car* c = cars_->find(r.label))
                    if (car_allowed(c)) list_.push_back(c);
        } else if (const auto it = makers_.find(what); it != makers_.end()) {
            list_ = it->second;
            std::stable_sort(list_.begin(), list_.end(), car_name_less);
        }
    }
    void choose(const CarCatalog::Car* c) {
        if (!car_allowed(c)) return;
        if (!o_.colors) {
            const PickedCar picked{c->label, c->label == o_.now.label ? o_.now.paint : recent_paint(c->label)};
            record_recent(picked);
            chosen_(picked);
            done_ = true;
            return;
        }
        car_row_ = rows_.selected;
        car_ = c;
        const int n = int(cars_->paints(c->label).size());
        const int paint = c->label == o_.now.label ? o_.now.paint : recent_paint(c->label);
        rows_.selected = std::clamp(paint, 0, n - 1);
        rows_.scroll.first = 0;
    }
    std::string car_value(const CarCatalog::Car* c, bool twin) {
        // The catalogued figure (display_ps; never stats() per row: that builds a showroom car).
        // No catalogued figure: a dash, not a blank (the panel shows the showroom figure instead).
        const int power_ps = cars_->display_ps(*c);
        std::string v = power_ps > 0 ? std::to_string(int(std::lround(power_ps * 0.98619f))) + " HP" : "— HP";
        if (speed_sorted()) { // the order is visible: estimated top speed first in the row
            const float kmh = speed_of(c);
            v = (kmh > 0 ? std::to_string(int(std::lround(kmh))) + " km/h  " : std::string("— km/h  ")) + v;
        }
        if (c->layout()[0]) v += (v.empty() ? "" : "  ") + std::string(c->layout());
        if (is_favorite(c->label)) v += (v.empty() ? "" : "  ") + std::string("*");
        if (twin) v += (v.empty() ? "" : "  ") + c->label;
        return v;
    }
    void car_rows() {
        if (list_title_ == kGarage) {
            // Garage cars race as built, in their own paint: chosen straight away, no color page.
            for (size_t i = 0; i < list_.size() && i < garage_at_.size(); ++i) {
                const CarPickerOptions::GarageCar& g = o_.garage[size_t(garage_at_[i])];
                const int at = garage_at_[i];
                std::string value = !g.note.empty() ? g.note
                                    : g.power_ps > 0 ? std::to_string(int(std::lround(float(g.power_ps) * 0.98619f))) + " HP"
                                                     : car_value(list_[i], false); // (as built: its tuned power)
                if (is_garage_favorite(at)) value += "  *";
                PageRow& row = rows_.action(list_[i]->name, value, "race it as built",
                                            [this, at] { go_ = [this, at] { o_.garage_chosen(at), done_ = true; }; });
                row.other = [this, at] { go_ = [this, at] { toggle_garage_favorite(at); }; };
                row.other_hint = is_garage_favorite(at) ? "remove favorite" : "favorite";
            }
            if (list_.empty()) rows_.info(o_.garage.empty() ? "No garage cars you may race here" : "No cars here", "");
            return;
        }
        for (size_t i = 0; i < list_.size(); ++i) {
            const CarCatalog::Car* c = list_[i];
            if (list_title_ == "Favorites" && i < garage_at_.size() && garage_at_[i] >= 0) {
                const int at = garage_at_[i];
                const CarPickerOptions::GarageCar& g = o_.garage[size_t(at)];
                // As built: its tuned power in the row, not the stock figure.
                const std::string value = g.power_ps > 0
                    ? std::to_string(int(std::lround(float(g.power_ps) * 0.98619f))) + " HP  tuned"
                    : car_value(c, false) + "  tuned";
                PageRow& row = rows_.action(c->name + " (Garage)", value, "race it as built",
                                            [this, at] { go_ = [this, at] { o_.garage_chosen(at), done_ = true; }; });
                row.other = [this, at] { go_ = [this, at] { toggle_garage_favorite(at); }; };
                row.other_hint = "remove favorite";
                continue;
            }
            const bool twin = (i > 0 && list_[i - 1]->name == c->name) || (i + 1 < list_.size() && list_[i + 1]->name == c->name);
            PageRow& row = rows_.action(c->name, car_value(c, twin), o_.colors ? "choose its color" : "choose it",
                                        [this, c] { go_ = [this, c] { choose(c); }; });
            row.other = [this, c] { go_ = [this, c] { toggle_favorite(c); }; };
            row.other_hint = is_favorite(c->label) ? "remove favorite" : "favorite";
        }
        if (list_.empty()) rows_.info("No cars here", "");
    }
    void build() {
        rows_built_ = true;
        rows_.rows.clear();
        if (car_) {
            const std::vector<CarCatalog::Paint>& paints = cars_->paints(car_->label);
            for (size_t i = 0; i < paints.size(); ++i)
                rows_.action(paints[i].name, "", "race in this color", [this, i] {
                    go_ = [this, i] {
                        const PickedCar picked{car_->label, int(i)};
                        record_recent(picked);
                        chosen_(picked), done_ = true;
                    };
                });
            return;
        }
        if (mode_ == Mode::Makers) {
            int k = 0;
            auto entry = [&](const std::string& name, const std::string& value, const std::string& hint, Mode mode) {
                const int row = k++;
                rows_.action(name, value, hint, [this, row, name, mode] {
                    go_ = [this, row, name, mode] {
                        maker_row_ = row;
                        if (mode == Mode::Find) {
                            mode_ = Mode::Find, list_title_ = "Find a car", refresh_find(), rows_.selected = 0;
                        } else {
                            open_list(name), rows_.selected = 0;
                        }
                        rows_.scroll.first = 0;
                    };
                });
            };
            entry("Find a car", filters_active() ? "filters on" : "search & filters", "search by name, sort by speed, filter by power and layout", Mode::Find);
            entry("Favorites", std::to_string(favorites_.size() + (o_.garage_chosen ? garage_favorites_.size() : 0)), "your favorite cars", Mode::List);
            entry("Recent cars", std::to_string(recent_.size()), "cars you chose lately", Mode::List);
            entry(kEvery, std::to_string(allowed_.size()), "list them", Mode::List);
            entry(kFastest, "fastest first", "every car by estimated top speed, fastest to slowest", Mode::List);
            for (const auto& [m, cars] : makers_) entry(m, std::to_string(cars.size()), "list its cars", Mode::List);
            return;
        }
        if (mode_ == Mode::Find) {
            rows_.action("Search", query_.empty() ? std::string("(type a name)") : query_, "type a car or maker name",
                         [this] { go_ = [this] { ask_search(); }; });
            rows_.choice("Ranking", {"Name (A to Z)", "HP: highest first", "HP: lowest first", "Top speed: fastest first",
                                     "Top speed: slowest first"},
                         size_t(sort_), [this](size_t i) {
                             sort_ = int(i); // ranking by HP or top speed: the user chooses
                             refresh_find();
                         });
            static const int kPowerLimits[] = {0, 150, 200, 250, 300, 400, 500, 600, 800, 1000};
            std::vector<std::string> power_names;
            size_t power_at = 0;
            for (size_t i = 0; i < sizeof(kPowerLimits) / sizeof(kPowerLimits[0]); ++i) {
                power_names.push_back(kPowerLimits[i] ? "Up to " + std::to_string(kPowerLimits[i]) + " HP" : "Any power");
                if (kPowerLimits[i] == max_hp_) power_at = i;
            }
            rows_.choice("Max power", power_names, power_at, [this](size_t i) {
                max_hp_ = kPowerLimits[i];
                refresh_find();
            });
            rows_.action("Custom max HP", max_hp_ > 0 ? std::to_string(max_hp_) + " HP" : std::string("(type your HP)"),
                         "type your own max HP number", [this] { go_ = [this] { ask_custom_hp(); }; });
            static const char* const kLayouts[] = {"Any layout", "FR", "FF", "4WD", "MR", "RR"};
            rows_.choice("Drivetrain", std::vector<std::string>(kLayouts, kLayouts + 6), size_t(drivetrain_ + 1), [this](size_t i) {
                drivetrain_ = int(i) - 1;
                refresh_find();
            });
            rows_.choice("Race cars only", {"Off", "On"}, race_only_ ? 1 : 0, [this](size_t i) {
                race_only_ = i != 0;
                refresh_find();
            });
            PageRow& clear = rows_.action("Clear search & filters", "", "show every car again", [this] {
                go_ = [this] {
                    query_.clear(), max_hp_ = 0, drivetrain_ = -1, race_only_ = false, sort_ = 0, refresh_find(), rows_.selected = 0;
                };
            });
            clear.enabled = filters_active() || sort_ != 0;
            rows_.heading(list_.empty() ? "No cars match" : std::to_string(list_.size()) + (list_.size() == 1 ? " car" : " cars"));
            car_rows();
            return;
        }
        car_rows();
        if (want_ >= 0) rows_.selected = std::exchange(want_, -1), rows_.scroll.first = std::max(0, rows_.selected - 8);
    }

    std::shared_ptr<CarCatalog> cars_;
    CarPickerOptions o_;
    std::function<void(const PickedCar&)> chosen_;
    struct MakerInfo {
        std::string name, key, country;
        int count = 0;
    };
    std::map<std::string, std::vector<const CarCatalog::Car*>> makers_;
    std::vector<MakerInfo> makers_list_;
    int grid_sel_ = 0, grid_first_row_ = 0, tab_ = 0;
    float top_ = 28; // where the list and the panel start (below the tab bar when it is shown)
    std::vector<int> garage_at_; // Garage list: each row's place in o_.garage
    int gt3_index_ = 0, gt3_paint_ = 0; // MakerCars: the car in list_, its paint
    gt3r::PointerInput pointer_;
    gt3r::HitList hits_;
    DragScroll grid_drag_, paint_drag_; // touch drag: makers grid rows, paint column
    int strip_drag_steps_ = 0;          // touch drag along the thumbnail strip
    std::map<std::string, Logo> logos_, flags_;
    // Runtime model/thumbnail audit (GT4R_GT3_AUDIT=<path>): batches of cars rendered
    // through the thumbnail strip's own 3D path, modeled or not, written as TSV.
    std::string audit_path_;
    size_t audit_at_ = 0;
    int audit_wait_ = 0;
    std::vector<std::pair<std::string, bool>> audit_results_;
    bool audit_started_ = false;
    std::vector<const CarCatalog::Car*> allowed_;
    Mode mode_ = Mode::Makers;
    std::string list_title_;
    std::vector<const CarCatalog::Car*> list_;
    const CarCatalog::Car* car_ = nullptr;
    int car_row_ = 0, maker_row_ = 0, want_ = -1;
    PageRows rows_;
    bool rows_built_ = false; // built in update, reused by render (not rebuilt twice a frame)
    int logo_budget_ = 4;     // maker logos decoded per frame at most (scrolling stays smooth)
    std::map<std::string, std::unique_ptr<CarIcon>> pictures_;
    CarPreview3D preview_; // the highlighted car's 3D model over its picture
    std::function<void()> go_;
    bool done_ = false;
    // Search & filters, favorites, recents.
    std::string query_, lower_query_;
    int max_hp_ = 0, drivetrain_ = -1, sort_ = 0; // ranking: 0 name, 1/2 HP high/low, 3/4 top speed fast/slow
    std::map<std::string, float> speeds_;       // label -> estimated top speed km/h (speed_of)
    bool speeds_ready_ = false;
    bool race_only_ = false;
    bool lists_loaded_ = false;
    int pending_tab_ = -1; // section to open once favorites/recent are loaded
    App* app_ = nullptr;
    gt3r::IniDocument* config_ = nullptr;
    std::vector<std::string> favorites_;
    std::vector<std::string> garage_favorites_; // "label:paint:slot" of favorite garage cars
    std::vector<PickedCar> recent_;
    bool typing_ = false, typing_started_ = false, typing_hp_ = false; // typing the custom max HP, not the search
    std::string hp_query_;
    int hp_backup_ = 0; // max HP before typing (Cancel restores it)
    gt3r::TextKeyboard keys_;
    gt3r::TextKeyboard::Result typed_ = gt3r::TextKeyboard::Result::None;
    SDL_Window* window_ = nullptr;
};

} // namespace

void record_recent_car(gt3r::IniDocument& config, const PickedCar& picked) {
    std::vector<std::string> entries;
    entries.push_back(picked.label + ":" + std::to_string(picked.paint));
    for (const std::string& e : config_list(config, "recent")) {
        const size_t colon = e.rfind(':');
        if ((colon == std::string::npos ? e : e.substr(0, colon)) != picked.label) entries.push_back(e);
        if (entries.size() >= 12) break;
    }
    config_list_set(config, "recent", entries);
}

std::vector<u8> maker_flag_rgba(const std::string& maker_key) {
    const char* code = maker_country_of(maker_key);
    return code && *code ? paint_flag_rgba(code) : std::vector<u8>{};
}

std::unique_ptr<Screen> make_car_picker(App&, std::shared_ptr<CarCatalog> cars, CarPickerOptions options, std::function<void(const PickedCar&)> chosen) {
    return std::make_unique<CarPickerScreen>(std::move(cars), std::move(options), std::move(chosen));
}

} // namespace gt4r
