// The online leaderboard on the game's own menus (menu/leaderboard_page.h): the project's page run in a menu runtime of its own, over
// whatever opened it, with the open disc's pictures, fonts and sounds. The times come through net::BoardQuery, looked at each frame.
// When the page cannot be shown (a disc without the pictures, a script error) Settings > Leaderboard lists the times itself.

#include "gt4r/app/app.h"
#include "gt4r/app/game_area.h"
#include "gt4r/app/car_picker.h"
#include "gt4r/app/menu_painter.h"
#include "gt4r/app/scoreboard.h"
#include "gt4r/app/sixtieths.h"
#include "gt4r/audio/app_sound.h"
#include "gt4r/formats/db/mod_cars.h"
#include "gt4r/formats/db/specdb.h"
#include "gt4r/menu/game_settings.h"
#include "gt4r/menu/leaderboard_page.h"
#include "gt4r/menu/runtime.h"
#include "gt4r/menu/text_table.h"
#include "gt4r/save/host_files.h"

#include "base/log.h"
#include "vfs/vfs.h"

#include <algorithm>

namespace gt4r {

namespace {

using menu::LeaderboardPage;
using Query = net::BoardQuery;

const Disc* failed_disc = nullptr; // the disc whose page could not be shown (until another is opened)

class LeaderboardScreen : public Screen {
public:
    explicit LeaderboardScreen(App& app) {
        try {
            start(app);
        } catch (const std::exception& e) {
            error_ = e.what();
        }
    }

    bool follows_aspect() const override { return true; }
    bool holds_dynamic_resolution() const override { return true; }
    gt3r::TouchLayout touch_layout() const override { return gt3r::TouchLayout::Menu; }

    void update(App& app, double dt) override {
        query_.poll();
        if (query_.state() != seen_) take_answer();
        if (error_.empty()) run(app, dt);
        if (!error_.empty()) {
            LOG_WARN("Leaderboard: the menus' page cannot be shown (%s): the settings list the times", error_.c_str());
            failed_disc = app.disc();
            return app.pop();
        }
        if (menus_->finished()) app.pop();
    }

    void render(App&, Ui& ui) override {
        ui.fill(0, 0, ui.width(), Ui::kHeight, {0, 0, 0});
        if (!menus_ || !painter_) return;
        const float scale = float(Ui::kHeight) / 480.0f, x = (ui.width() - 640 * scale) / 2;
        painter_->draw(*menus_, x, scale);
        if (const float cover = menus_->fade_cover(); cover > 0) ui.fill(0, 0, ui.width(), float(Ui::kHeight), Color{0, 0, 0, u8(std::clamp(cover, 0.0f, 1.0f) * 255.0f)});
    }

private:
    void start(App& app) {
        gt3r::Vfs* vfs = app.vfs();
        if (!vfs || !app.db()) throw FormatError("no disc is open");
        page_.player = Scoreboard::player_name(app), page_.named = Scoreboard::named(app);
        page_.cars_wanted = [&app] { return cars(app); };
        page_.on_ask = [this](const std::string& course, const Query::Filter& filter) {
            query_.start(course, filter);
            seen_ = Query::State::Asking;
        };
        page_.on_web = [&app] {
            if (!app.scripted()) SDL_OpenURL("https://gtmods.site/gt4-re-specii/leaderboards");
        };
        // (menus_config names no data folder: nothing of the player's is written, their options only read)
        menus_ = std::make_unique<menu::Runtime>(LeaderboardPage::reader([vfs](const std::string& path) { return vfs->read(path); }), menus_config(app, "option"));
        page_.set_tracks(tracks(app, menus_->language()));
        // Only the effects: a game under this page keeps its music.
        menus_->on_sound = [&app](const menu::SoundCall& call) {
            if (call.object != "sound" || call.method != "play" || call.args.empty()) return;
            if (audio::AppSound* sound = app.sound()) sound->menu().play(call.args[0].to_string());
        };
        painter_ = make_menu_painter(app); // (it measures the texts: before the project)
        menus_->boot();
        if (const std::optional<std::string> t = host::read_text(app.save_dir() + "gt4r-options.txt")) menus_->game().options_from_text(*t);
        menus_->on_options = [&app](const menu::GameSettings& s) {
            if (audio::AppSound* sound = app.sound()) sound->menu().set_effect_option(s.menu.effects);
        };
        menus_->options_changed();
        page_.install(*menus_);
        menus_->beside = game_area::menu_side();
        menus_->start_project(LeaderboardPage::kProject);
        check();
    }

    void run(App& app, double dt) {
        try {
            send_menu_keys(*menus_, app.menu());
            painter_->pointer(app, *menus_);
            time_ += dt;
            const menu::Runtime::Pad pad = menu_runtime_pad(app.menu_pad());
            for (int steps = take_sixtieths(time_); steps > 0 && !menus_->finished(); --steps) menus_->set_pad(pad), menus_->update();
            check();
        } catch (const std::exception& e) {
            error_ = e.what();
        }
    }

    // Whether the page's script says it cannot go on, or stopped at an error.
    void check() {
        if (!page_.failure().empty()) error_ = page_.failure();
        for (const std::string& line : menus_->log())
            if (error_.empty() && (line.find("script error") != std::string::npos || line.find("stopped:") != std::string::npos)) error_ = line;
    }

    void take_answer() {
        seen_ = query_.state();
        if (seen_ == Query::State::Ready) page_.show(LeaderboardPage::State::Ready, query_.rows(), query_.detailed());
        else if (seen_ == Query::State::Failed) page_.show(LeaderboardPage::State::Failed);
    }

    // The disc's courses the board keeps times of, by the names of Gran Turismo mode's pages (the database names few of them). Not
    // the photo places, the cone courses, the test course's distances and the drag strip.
    static std::vector<LeaderboardPage::Track> tracks(App& app, const std::string& language) {
        std::vector<LeaderboardPage::Track> out;
        menu::TextTable names;
        if (const std::optional<Bytes> file = app.vfs()->read("projects/gtmode/" + language + "/rtext.rt2"); file && menu::TextTable::is_table(*file)) names = menu::TextTable::parse(*file);
        for (const db::CourseEntry& c : app.db()->courses()) {
            if (!LeaderboardPage::has_times(c.label) || !app.vfs()->exists("crs/" + c.label)) continue;
            // (Tourist Trophy's versions and the 24 hours' have the name of the course they are of.)
            const bool bike = c.label.rfind("tt_", 0) == 0 && names.find("CourseName", c.label.substr(3));
            const bool day = c.label.size() > 2 && c.label.compare(c.label.size() - 2, 2, "24") == 0;
            const std::string* name = names.find("CourseName", bike ? c.label.substr(3) : c.label);
            if (std::none_of(out.begin(), out.end(), [&](const LeaderboardPage::Track& t) { return t.label == c.label; }))
                out.push_back({c.label, (name && !name->empty() ? *name : c.name.empty() ? c.label : c.name) + (bike ? " (Bike)" : day ? " (24 h)" : "")});
        }
        return out;
    }

    // The disc's own cars (the board takes no mod's).
    static std::vector<LeaderboardPage::Car> cars(App& app) {
        std::vector<LeaderboardPage::Car> out;
        const std::shared_ptr<CarCatalog> catalog = CarCatalog::of(app);
        for (const CarCatalog::Car& c : catalog->cars())
            if (!app.db()->mod_cars().def(c.label)) out.push_back({c.label, c.name, c.maker});
        return out;
    }

    LeaderboardPage page_; // (outlives the menus)
    Query query_;
    Query::State seen_ = Query::State::Idle; // what the page was last told
    std::unique_ptr<menu::Runtime> menus_;
    std::unique_ptr<MenuPainter> painter_;
    double time_ = 0;
    std::string error_;
};

} // namespace

bool leaderboard_page_shown(App& app) { return app.disc() && app.disc()->info().specii && app.db() && failed_disc != app.disc(); }

std::unique_ptr<Screen> make_leaderboard_screen(App& app) { return std::make_unique<LeaderboardScreen>(app); }

} // namespace gt4r
