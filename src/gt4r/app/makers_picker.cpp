// The online lobby's car choosing in VERSION 1's layer (GT4 Revisited 0.3.0's makers
// section: makers grid -> maker's cars, paints left, car center, strip bottom), with
// ALL of Johan's v2-v4 additions carried into this layer:
//   real small flags on maker tiles; Spec II informations panel; close->back->360 spin
//   (makers + YOUR CAR; other filters still); old sections tabs (Garage/Find a car/
//   Fastest/Rally/Favorites/Recent/Every car) over this grid; screen buttons visible;
//   custom HP + ranking in Find a car (sections picker); power limit <= (only cars at
//   or under the limit listed, exactly-at-limit allowed; no allowed/all switch); no big arrow
//   sliders (touch drag); optimized (cached logos/flags/paints, logo decode budget).

#include "gt4r/app/makers_picker.h"

#include "gt4r/app/app.h"
#include "gt4r/app/car_preview3d.h"
#include "gt4r/app/mod_car_pictures.h"
#include "gt4r/audio/app_sound.h"

#include "app/lobby_pickers.h"
#include "formats/gs_memory.h"
#include "formats/tex1.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace gt4r {

namespace {

// The disc's Tex1 pictures by path, uploaded when first drawn (as GT4's lobby side draws them).
class DiscPictures {
public:
    DiscPictures() = default;
    DiscPictures(const DiscPictures&) = delete;
    DiscPictures& operator=(const DiscPictures&) = delete;
    ~DiscPictures() {
        for (auto& [path, p] : pictures_)
            if (p.texture) SDL_DestroyTexture(p.texture);
        for (auto& [key, t] : flags_)
            if (t) SDL_DestroyTexture(t);
    }
    // Fitted into `dst` and centered. False: no such picture.
    bool draw(App& app, const std::string& path, const SDL_FRect& dst, float alpha = 1, float bright = 1) {
        auto [it, fresh] = pictures_.try_emplace(path);
        Picture& p = it->second;
        if (fresh && app.vfs()) {
            auto decode = [&app](const std::string& file) -> std::optional<gt3r::Tex1::Image> {
                try {
                    const std::optional<Bytes> data = app.vfs()->read(file);
                    if (!data || !gt3r::Tex1::is_tex1(*data)) return std::nullopt;
                    const gt3r::Tex1 set = gt3r::Tex1::parse(*data);
                    if (set.textures.empty()) return std::nullopt;
                    gt3r::GsMemory gs;
                    set.upload(*data, gs);
                    return set.decode(gs, 0);
                } catch (const std::exception&) {
                    return std::nullopt; // (no picture)
                }
            };
            std::optional<gt3r::Tex1::Image> img = decode(path);
            if (!img && path.rfind("piece/car_mini/", 0) == 0) img = mod_car_picture(app, path, decode);
            if (img && std::none_of(img->rgba.begin(), img->rgba.end(), [](u32 pixel) { return pixel >> 24; })) img.reset();
            if (img && img->width && img->height)
                if (SDL_Texture* t = SDL_CreateTexture(app.renderer(), SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                                       int(img->width), int(img->height))) {
                    SDL_UpdateTexture(t, nullptr, img->rgba.data(), int(img->width) * 4);
                    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
                    p.texture = t, p.aspect = float(img->layout_width()) / float(std::max(1u, img->layout_height()));
                }
        }
        if (!p.texture || dst.w <= 0 || dst.h <= 0) return false;
        SDL_FRect at = dst;
        const float want = dst.w / dst.h;
        if (want > p.aspect) at.w = dst.h * p.aspect, at.x += (dst.w - at.w) / 2;
        else at.h = dst.w / p.aspect, at.y += (dst.h - at.h) / 2;
        const u8 b = u8(std::clamp(bright, 0.0f, 1.0f) * 255 + 0.5f);
        SDL_SetTextureColorMod(p.texture, b, b, b);
        SDL_SetTextureAlphaModFloat(p.texture, std::clamp(alpha, 0.0f, 1.0f));
        SDL_RenderTexture(app.renderer(), p.texture, nullptr, &at);
        return true;
    }
    bool known(const std::string& path) const { return pictures_.count(path) > 0; }
    // The maker's real country flag (48x32 painted RGBA from car_picker), cached per maker key.
    bool flag(App& app, const std::string& maker_key, const SDL_FRect& dst, float alpha = 1) {
        auto [it, fresh] = flags_.try_emplace(maker_key, nullptr);
        if (fresh) {
            const std::vector<u8> rgba = maker_flag_rgba(maker_key);
            if (rgba.size() == size_t(48 * 32 * 4))
                if (SDL_Texture* t = SDL_CreateTexture(app.renderer(), SDL_PIXELFORMAT_RGBA32,
                                                       SDL_TEXTUREACCESS_STATIC, 48, 32)) {
                    SDL_UpdateTexture(t, nullptr, rgba.data(), 48 * 4);
                    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
                    it->second = t;
                }
        }
        if (!it->second) return false;
        SDL_SetTextureAlphaModFloat(it->second, std::clamp(alpha, 0.0f, 1.0f));
        SDL_RenderTexture(app.renderer(), it->second, nullptr, &dst);
        return true;
    }

private:
    struct Picture {
        SDL_Texture* texture = nullptr;
        float aspect = 1;
    };
    std::map<std::string, Picture> pictures_;
    std::map<std::string, SDL_Texture*> flags_;
};

// Spec II's side of GT4's makers pages.
class MakersSide : public gt3r::PickerSide {
public:
    MakersSide(App& app, std::shared_ptr<CarCatalog> cars, std::vector<std::string> favorites,
               std::vector<CarPickerOptions::GarageCar> garage = {})
        : app_(app), cars_(std::move(cars)), base_favorites_(favorites), garage_(std::move(garage)) {
        // Same favorites store as the sections picker: saved-game favorites (base)
        // merged with the picker's own marks in the app config.
        const std::vector<std::string> merged = merged_favorites(app_.config(), base_favorites_);
        favorites_.insert(merged.begin(), merged.end());
        if (cars_)
            for (const CarCatalog::Car& c : cars_->cars())
                maker_keys_.try_emplace(c.maker.empty() ? std::string("Other") : c.maker, c.maker_key);
    }

    SDL_Renderer* renderer() override { return app_.renderer(); }
    const gt3r::MenuInput& menu() override { return app_.menu(); }
    void sound(const char* name) override {
        if (audio::AppSound* s = app_.sound()) s->menu().play(name);
    }
    void begin_frame() { logo_budget_ = 4; } // logo decodes capped per frame (v4 optimization)
    std::vector<gt3r::PaintInfo> paints(const gt3r::PickerCar& c) override {
        std::vector<gt3r::PaintInfo> out;
        if (cars_)
            for (const CarCatalog::Paint& p : cars_->paints(c.label))
                out.push_back({u32(p.rgb[0]) | u32(p.rgb[1]) << 8 | u32(p.rgb[2]) << 16, p.name});
        if (out.empty()) out.push_back({0x808080, ""});
        if (c.garage >= 0) return {out[size_t(std::clamp(c.paint, 0, int(out.size()) - 1))]}; // (its own)
        return out;
    }
    bool car_icon(const gt3r::PickerCar& c, const SDL_FRect& dst, float alpha = 1, float bright = 1) override {
        return pictures_.draw(app_, "piece/car_mini/" + c.label + ".img", dst, alpha, bright);
    }
    bool draw_car(const SDL_FRect& dst, const gt3r::PickerCar& c, int paint) override {
        // Close -> goes back -> slow 360 spin, exactly like Johan's video (makers layer).
        if (preview_.draw(app_, c.label, paint, dst, {}, true)) {
            stage_wait_ = 0, stage_shown_.clear();
            return true;
        }
        // No pixelated pop (Johan's comparison video): the disc's small car_mini picture
        // scaled up to the stage flashed in while the 3D model loaded on every car/paint
        // switch. Keep the stage clean (backdrop only) until the model is ready; the
        // picture is only a last resort if 3D never arrives (no GPU / missing model).
        const std::string key = c.label + "#" + std::to_string(paint);
        if (key != stage_shown_) stage_shown_ = key, stage_wait_ = 0;
        if (++stage_wait_ < 180) return true; // ~3 s of clean stage while it loads
        return car_icon(c, dst);
    }
    // A garage car's figures as built (tuned parts/settings/engine condition, from
    // the lobby's GarageCar), or null for a catalog car. Johan's garage bug: the
    // makers layer showed stock figures for tuned garage cars.
    const CarPickerOptions::GarageCar* garage_car(const gt3r::PickerCar& c) const {
        return c.garage >= 0 && c.garage < int(garage_.size()) ? &garage_[size_t(c.garage)] : nullptr;
    }
    std::vector<std::pair<std::string, std::string>> specs(const gt3r::PickerCar& c) override {
        std::vector<std::pair<std::string, std::string>> out;
        if (const CarCatalog::Car* car = cars_ ? cars_->find(c.label) : nullptr) {
            const CarPickerOptions::GarageCar* g = garage_car(c);
            if (car->year) out.emplace_back("Year", std::to_string(car->year));
            const float ps = g && g->power_ps > 0 ? g->power_ps : float(cars_->display_ps(*car));
            if (ps > 0) out.emplace_back("Power", std::to_string(int(std::lround(ps * 0.98619f))) + " HP");
            const int kg = g && g->weight_kg > 0 ? g->weight_kg : car->weight_kg;
            if (kg) out.emplace_back("Weight", std::to_string(kg) + " kg");
            if (car->layout()[0]) out.emplace_back("Layout", car->layout());
        }
        if (c.garage >= 0) out.emplace_back("Setup", "garage parts and settings");
        return out;
    }
    // Car informations in the Spec II panel look, cleanly merged at the right of the
    // v1 car screen: Power HP (PS) HP main, Top speed km/h (mph), Class/Year/Drive/
    // Torque/Weight, Performance (estimated) bars. Real per-car data.
    bool draw_info(gt3r::Ui& ui, const gt3r::PickerCar& c, const SDL_FRect& dst) override {
        const CarCatalog::Car* car = cars_ ? cars_->find(c.label) : nullptr;
        if (!car) return false;
        const float x = dst.x, y0 = dst.y, w = dst.w;
        ui.fill_round(x, y0, w, dst.h, 5, colors::kPanel);
        ui.frame_round(x, y0, w, dst.h, 5, 1, colors::kOutline);
        CarCatalog::Stats stats = cars_->stats(car->label);
        const int catalog_ps = cars_->display_ps(*car);
        float power_ps = catalog_ps > 0 ? float(catalog_ps) : stats.power_ps;
        // A garage car: its own figures as built (tuned), not the stock car's, in the
        // panel and the bars below (same override as the sections picker, upstream 1.1.1).
        if (const CarPickerOptions::GarageCar* g = garage_car(c)) {
            if (g->power_ps > 0) power_ps = float(g->power_ps);
            if (g->weight_kg > 0) stats.weight_kg = float(g->weight_kg);
            if (g->top_speed_kmh > 0) stats.top_speed_kmh = g->top_speed_kmh;
        }
        float y = y0 + 8;
        char buf[96];
        if (power_ps > 0) {
            std::snprintf(buf, sizeof buf, "Power: %d HP (%d PS)", int(std::lround(power_ps * 0.98619f)),
                          int(std::lround(power_ps)));
            ui.text_fit(x + 8, y, buf, w - 16, colors::kText), y += 14;
        }
        if (stats.top_speed_kmh > 0) {
            std::snprintf(buf, sizeof buf, "Top speed: %d km/h (%d mph)", int(std::lround(stats.top_speed_kmh)),
                          int(std::lround(stats.top_speed_kmh * 0.621371f)));
            ui.text_fit(x + 8, y, buf, w - 16, colors::kText), y += 14;
        }
        auto stat = [&](const char* label, const std::string& value) {
            ui.text(x + 8, y, label, colors::kDim);
            ui.text_right(x + w - 8, y, value, colors::kText);
            y += 14;
        };
        stat("Class", car->race_car() ? "Race car" : car->category == 2 ? "Tuning" : car->category == 3 ? "Concept" : "Normal");
        stat("Year", car->year > 0 ? std::to_string(car->year) : "-");
        stat("Drive", car->layout()[0] ? car->layout() : "-");
        if (stats.torque_kgfm > 0) {
            std::snprintf(buf, sizeof buf, "%.1f kgfm", double(stats.torque_kgfm));
            stat("Torque", buf);
        } else stat("Torque", "-");
        const float weight = stats.weight_kg > 0 ? stats.weight_kg : float(car->weight_kg);
        stat("Weight", weight > 0 ? std::to_string(int(std::lround(weight))) + " kg" : "-");
        if (c.garage >= 0) stat("Setup", "garage");
        // Performance bars, same estimates as the Spec II picker panel.
        auto clamp01 = [](float v) { return std::clamp(v, 0.0f, 1.0f); };
        float speed = stats.top_speed_kmh > 0 ? clamp01((stats.top_speed_kmh - 140.0f) / 220.0f) : -1;
        float accel = -1;
        if (power_ps > 0 && weight > 0)
            accel = clamp01(std::log(power_ps / (weight / 1000.0f) / 40.0f) / std::log(1200.0f / 40.0f));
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
        const struct { const char* name; float v; } bars[] = {
            {"Speed", speed}, {"Accel.", accel}, {"Handling", handling}, {"Braking", braking}};
        bool any = false;
        for (const auto& b : bars) any = any || b.v >= 0;
        if (any) {
            y += 2;
            ui.text(x + 8, y, gt3r::Ui::clip("Performance (estimated)", w - 16), colors::kDim), y += 13;
            for (const auto& b : bars) {
                if (b.v < 0) continue;
                ui.text(x + 8, y, b.name, colors::kText);
                ui.bar(x + 56, y + 2, w - 64, 6, b.v, colors::kAccent);
                y += 12;
            }
        }
        return true;
    }
    std::string maker_title(const std::string& maker) override { return maker; }
    bool maker_flag(const std::string& maker, const SDL_FRect& dst, float alpha = 1) override {
        const auto it = maker_keys_.find(maker);
        if (it == maker_keys_.end() || it->second.empty()) return false;
        const bool drawn = pictures_.flag(app_, it->second, dst, alpha);
        if (drawn) { // thin outline, like the Spec II grid
            SDL_SetRenderDrawColor(app_.renderer(), 78, 86, 118, u8(255 * std::clamp(alpha, 0.0f, 1.0f)));
            SDL_RenderRect(app_.renderer(), &dst);
        }
        return drawn;
    }
    bool maker_logo(const std::string& maker, const SDL_FRect& dst, float alpha = 1) override {
        const auto kit = maker_keys_.find(maker);
        if (kit == maker_keys_.end() || kit->second.empty()) return false;
        // Resolve the logo path once per maker (cached); decode budget per frame.
        auto [it, fresh] = logo_paths_.try_emplace(maker);
        if (fresh) {
            for (const char* dir : {"piece/tuner_logo/", "piece/tuner_logo2/", "piece/maker_logo/"}) {
                std::string path = std::string(dir) + kit->second + ".img";
                if (pictures_.known(path)) { it->second = path; break; }
                if (logo_budget_ <= 0) { logo_paths_.erase(it); return false; } // name shows until its turn
                --logo_budget_;
                if (pictures_.draw(app_, path, dst, alpha)) { it->second = path; return true; }
            }
            return false;
        }
        if (it->second.empty()) return false;
        return pictures_.draw(app_, it->second, dst, alpha);
    }
    std::string garage_of() const override { return "GT Mode"; }
    bool favorite(const gt3r::PickerCar& c) override { return c.garage < 0 && favorites_.count(c.label) > 0; }
    // Square on a maker's cars makes the shown car a favorite (Johan, v7), persisted
    // exactly like the sections picker's toggle: [car_picker] favorite_N/unfavorite_N
    // in the app config, saved-game favorites unmarked there (the save is not written).
    bool can_change_favorites() const override { return true; }
    void set_favorite(const gt3r::PickerCar& c, bool fav) override {
        if (c.garage >= 0) return;
        std::vector<std::string> marked = picker_favorite_labels(app_.config());
        std::vector<std::string> unmarked = picker_unfavorite_labels(app_.config());
        auto drop = [](std::vector<std::string>& v, const std::string& s) {
            v.erase(std::remove(v.begin(), v.end(), s), v.end());
        };
        if (fav) {
            drop(unmarked, c.label);
            if (std::find(marked.begin(), marked.end(), c.label) == marked.end()) marked.push_back(c.label);
            favorites_.insert(c.label);
        } else {
            drop(marked, c.label);
            if (std::find(base_favorites_.begin(), base_favorites_.end(), c.label) != base_favorites_.end() &&
                std::find(unmarked.begin(), unmarked.end(), c.label) == unmarked.end())
                unmarked.push_back(c.label);
            favorites_.erase(c.label);
        }
        config_list_set("favorite", marked);
        config_list_set("unfavorite", unmarked);
        app_.save_config();
    }

private:
    // The picker's config lists, numbered from 1 without gaps (as car_picker writes them).
    void config_list_set(const char* key, const std::vector<std::string>& values) {
        gt3r::IniDocument& config = app_.config();
        for (int i = 1;; ++i) {
            const std::string k = std::string(key) + "_" + std::to_string(i);
            if (i <= int(values.size())) config.set("car_picker", k, values[size_t(i - 1)]);
            else if (config.get("car_picker", k)) config.remove("car_picker", k);
            else break;
        }
    }
    App& app_;
    std::shared_ptr<CarCatalog> cars_;
    std::vector<std::string> base_favorites_; // the saved game's favorites
    std::vector<CarPickerOptions::GarageCar> garage_; // as-built figures, by PickerCar::garage
    std::set<std::string> favorites_;
    std::map<std::string, std::string> maker_keys_; // maker name -> maker_key (flags/logos)
    std::map<std::string, std::string> logo_paths_; // maker name -> resolved logo path ("" none)
    int logo_budget_ = 4;
    DiscPictures pictures_;
    CarPreview3D preview_;
    std::string stage_shown_; // label#paint the stage is waiting on (no pixelated pop)
    int stage_wait_ = 0;      // frames waited for its 3D model
};

class MakersPickerScreen : public Screen {
public:
    MakersPickerScreen(App& app, std::shared_ptr<CarCatalog> cars, CarPickerOptions o,
                       std::function<void(const PickedCar&)> chosen)
        : app_(app), cars_(cars), o_(std::move(o)), chosen_(std::move(chosen)),
          side_(app, cars, o_.favorites, o_.garage) {
        int selected = 0;
        if (o_.garage_chosen)
            for (size_t i = 0; i < o_.garage.size(); ++i) {
                const CarPickerOptions::GarageCar& g = o_.garage[i];
                const CarCatalog::Car* car = cars_->find(g.label);
                gt3r::PickerCar c;
                c.label = g.label;
                c.name = car ? car->name : g.label;
                c.maker = car && !car->maker.empty() ? car->maker : "Other";
                c.garage = int(i);
                c.paint = g.paint;
                list_.push_back(std::move(c));
            }
        // Every car is in the list; the pages list only the allowed ones, always
        // (no allowed/all switch; Square on a maker's cars makes a favorite).
        // Power limit <=: a car exactly at the limit is allowed and shown.
        for (const CarCatalog::Car& car : cars_->cars()) {
            if (car.label == o_.now.label) selected = int(list_.size());
            gt3r::PickerCar c;
            c.label = car.label;
            c.name = car.name;
            c.maker = car.maker.empty() ? "Other" : car.maker;
            list_.push_back(std::move(c));
        }
        pages_.open(side_, list_, selected, o_.now.paint,
                    [this](int i, int) { return note(i); },
                    [this](int i) { return allowed(i); });
        pages_.show_groups(); // start on the makers grid (v1 layer)
        // Old sections tabs over the grid; choosing one opens that section over
        // this layer (Triangle / Makers tab returns here).
        section_tabs_ = {{"Makers", 0}};
        if (o_.garage_chosen) section_tabs_.push_back({"Garage", 6});
        section_tabs_.insert(section_tabs_.end(),
                             {{"Find a car", 1}, {"Fastest", 2}, {"Rally", 7},
                              {"Favorites", 3}, {"Recent", 4}, {"Every car", 5}});
        std::vector<std::string> labels;
        for (const auto& t : section_tabs_) labels.push_back(t.first);
        pages_.set_sections(labels, [this](int i) { open_section(i); });
    }

    // Screen buttons stay visible when choosing cars (in Spec II they disappeared).
    gt3r::TouchLayout touch_layout() const override { return gt3r::TouchLayout::Menu; }

    void update(App& app, double) override {
        if (finished_) return app.pop(); // chosen in an old section over this layer
        if (o_.keep_open && !o_.keep_open(app)) return app.pop();
        // L2/R2 cycle the old sections from anywhere in this layer.
        if (app.menu().pressed(PadButton::L2) || app.menu().pressed(PadButton::R2)) {
            const int n = int(section_tabs_.size());
            open_section(app.menu().pressed(PadButton::R2) ? 1 % n : n - 1);
            return;
        }
        const gt3r::CarPages::Result r = pages_.update();
        if (r == gt3r::CarPages::Result::Cancelled) return app.pop();
        if (r != gt3r::CarPages::Result::Chosen || list_.empty()) return;
        const int index = std::clamp(pages_.car(), 0, int(list_.size()) - 1);
        if (!allowed(index)) { // not listed any more; kept as a guard
            side_.sound("disable");
            return;
        }
        const gt3r::PickerCar& c = list_[size_t(index)];
        if (c.garage >= 0) {
            if (o_.garage_chosen) o_.garage_chosen(c.garage);
        } else {
            const PickedCar picked{c.label, o_.colors ? pages_.paint() : (c.label == o_.now.label ? o_.now.paint : 0)};
            record_recent_car(app.config(), picked);
            app.save_config();
            chosen_(picked);
        }
        app.pop();
    }
    void render(App&, Ui& ui) override {
        side_.begin_frame();
        pages_.render(ui);
    }
    void on_event(App&, const SDL_Event& e) override { pages_.event(e); }

private:
    bool allowed(int i) const {
        if (i < 0 || i >= int(list_.size())) return false;
        const gt3r::PickerCar& c = list_[size_t(i)];
        if (c.garage >= 0) return true; // the lobby already filtered the garage (<= as raced)
        const CarCatalog::Car* car = cars_ ? cars_->find(c.label) : nullptr;
        if (!car) return false;
        if (o_.allowed && !o_.allowed(*car)) return false;
        if (o_.max_power_ps > 0) { // less or equal (<=)
            const int ps = cars_->display_ps(*car);
            if (ps <= 0 || ps > o_.max_power_ps) return false;
        }
        return true;
    }
    std::string note(int i) const {
        if (allowed(i)) return "";
        const gt3r::PickerCar& c = list_[size_t(std::clamp(i, 0, int(list_.size()) - 1))];
        if (o_.max_power_ps > 0 && c.garage < 0) {
            const int ps = cars_ ? cars_->display_ps(c.label) : 0;
            if (ps > o_.max_power_ps)
                return "Over the power limit: " + std::to_string(int(std::lround(ps * 0.98619f))) + " HP (limit " +
                       std::to_string(int(std::lround(o_.max_power_ps * 0.98619f))) + " HP)";
        }
        return "Not allowed in this lobby";
    }
    void open_section(int i) {
        if (i <= 0 || i >= int(section_tabs_.size())) return;
        CarPickerOptions o = o_;
        o.start_tab = section_tabs_[size_t(i)].second;
        o.return_on_back = true;
        if (o.garage_chosen) { // choosing a garage car completes this picker too
            auto garage_chosen = o.garage_chosen;
            o.garage_chosen = [this, garage_chosen](int g) {
                garage_chosen(g);
                finished_ = true;
            };
        }
        // Choosing in the section completes this picker too (finished_ pops it).
        app_.push(make_car_picker(app_, cars_, o, [this](const PickedCar& picked) {
            chosen_(picked);
            finished_ = true;
        }));
    }

    App& app_;
    std::shared_ptr<CarCatalog> cars_;
    CarPickerOptions o_;
    std::function<void(const PickedCar&)> chosen_;
    MakersSide side_;
    std::vector<gt3r::PickerCar> list_;
    std::vector<std::pair<std::string, int>> section_tabs_;
    bool finished_ = false;
    gt3r::CarPages pages_;
};

} // namespace

std::unique_ptr<Screen> make_makers_picker(App& app, std::shared_ptr<CarCatalog> cars, CarPickerOptions options,
                                           std::function<void(const PickedCar&)> chosen) {
    return std::make_unique<MakersPickerScreen>(app, std::move(cars), std::move(options), std::move(chosen));
}

} // namespace gt4r
