#include "gt4r/app/lobby_face.h"

#include "gt4r/app/car_picker.h"
#include "gt4r/app/game_area.h"
#include "gt4r/app/sixtieths.h"
#include "gt4r/audio/app_sound.h"
#include "gt4r/menu/game_settings.h"
#include "gt4r/save/host_files.h"

#include "base/log.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace gt4r {

namespace {
const Disc* failed_disc = nullptr; // the disc whose pages could not be shown (until another is opened)

// The menus' keys (send_menu_keys), but Square a key of its own (a row's other action) and Circle Cancel, as on the app's pages.
void send_keys(menu::Runtime& rt, const MenuInput& m) {
    static const std::pair<PadButton, menu::Key> keys[] = {
        {PadButton::Cross, menu::Key::Accept}, {PadButton::Triangle, menu::Key::Cancel}, {PadButton::Circle, menu::Key::Cancel},
        {PadButton::Start, menu::Key::Start},  {PadButton::Select, menu::Key::Select},   {PadButton::Square, menu::Key::Square},
        {PadButton::L1, menu::Key::L1},        {PadButton::R1, menu::Key::R1},           {PadButton::L2, menu::Key::L2},
        {PadButton::R2, menu::Key::R2},
    };
    send_menu_directions(rt, m, true);
    for (const auto& [button, key] : keys)
        if (m.pressed(button)) rt.key(key);
}
} // namespace

bool LobbyFace::wanted(App& app) {
    const char* e = std::getenv("GT4R_LOBBY_PAGES");
    return !(e && *e == '0') && app.disc() && app.disc()->info().specii && app.db() && app.vfs() && failed_disc != app.disc();
}

LobbyFace::LobbyFace(App& app, const menu::LobbyView& view, Act act, Picture picture) {
    try {
        gt3r::Vfs* vfs = app.vfs();
        page_.on_act = std::move(act);
        page_.show(view);
        // (menus_config names no data folder: nothing of the player's is written, their options only read)
        menus_ = std::make_unique<menu::Runtime>(menu::LobbyPage::reader([vfs](const std::string& path) { return vfs->read(path); }), menus_config(app, "online"));
        // Only the effects: the menus under this page keep their music.
        menus_->on_sound = [&app](const menu::SoundCall& call) {
            if (call.object != "sound" || call.method != "play" || call.args.empty()) return;
            if (audio::AppSound* sound = app.sound()) sound->menu().play(call.args[0].to_string());
        };
        painter_ = make_menu_painter(app); // (it measures the texts: before the project)
        painter_->course_map = [picture = std::move(picture)](const menu::LiveWidget& face, const SDL_FRect& dst, float, float) { picture(face.name, dst); };
        menus_->boot();
        if (const std::optional<std::string> t = host::read_text(app.save_dir() + "gt4r-options.txt")) menus_->game().options_from_text(*t);
        page_.install(*menus_);
        menus_->beside = game_area::menu_side();
        menus_->start_project(menu::LobbyPage::kProject);
    } catch (const std::exception& e) {
        error_ = e.what();
    }
    check(app);
}

void LobbyFace::update(App& app, double dt, menu::LobbyView view, bool keys) {
    if (!error_.empty()) return;
    try {
        page_.show(std::move(view));
        if (keys) {
            send_keys(*menus_, app.menu());
            painter_->pointer(app, *menus_);
        }
        time_ += dt;
        const menu::Runtime::Pad pad = menu_runtime_pad(keys ? app.menu_pad() : gt3r::PadState{});
        for (int steps = take_sixtieths(time_); steps > 0 && !menus_->finished(); --steps) menus_->set_pad(pad), menus_->update();
    } catch (const std::exception& e) {
        error_ = e.what();
    }
    check(app);
}

void LobbyFace::render(App&, Ui& ui) {
    ui.fill(0, 0, ui.width(), Ui::kHeight, {0, 0, 0});
    if (!menus_ || !painter_) return;
    const float scale = float(Ui::kHeight) / 480.0f, x = (ui.width() - 640 * scale) / 2;
    painter_->draw(*menus_, x, scale);
    if (const float cover = menus_->fade_cover(); cover > 0) ui.fill(0, 0, ui.width(), float(Ui::kHeight), Color{0, 0, 0, u8(std::clamp(cover, 0.0f, 1.0f) * 255.0f)});
}

// Whether the pages' script says it cannot go on, or stopped at an error.
void LobbyFace::check(App& app) {
    if (error_.empty()) error_ = page_.failure();
    if (menus_)
        for (const std::string& line : menus_->log())
            if (error_.empty() && (line.find("script error") != std::string::npos || line.find("stopped:") != std::string::npos)) error_ = line;
    if (error_.empty()) return;
    LOG_WARN("Online: the lobby's menu pages cannot be shown (%s): the app's own go on", error_.c_str());
    failed_disc = app.disc();
}

} // namespace gt4r
