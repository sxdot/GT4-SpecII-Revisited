#include "gt4r/app/game_dialog.h"

#include "gt4r/app/car_picker.h"
#include "gt4r/app/sixtieths.h"
#include "gt4r/audio/app_sound.h"

#include "base/log.h"
#include "vfs/vfs.h"

#include <cstdlib>
#include <utility>

namespace gt4r {

namespace {
const Disc* failed_disc = nullptr; // the disc whose dialog could not be opened (until another is)
}

std::unique_ptr<GameDialog> GameDialog::open(App& app, const menu::DialogText& text) {
    const char* e = std::getenv("GT4R_GAME_DIALOG");
    if ((e && *e == '0') || !app.disc() || !app.disc()->info().specii || !app.vfs() || failed_disc == app.disc()) return nullptr;
    std::unique_ptr<GameDialog> d(new GameDialog(text));
    const Uint64 start = SDL_GetTicksNS();
    try {
        gt3r::Vfs* vfs = app.vfs();
        d->menus_ = std::make_unique<menu::Runtime>(menu::DialogPage::reader([vfs](const std::string& path) { return vfs->read(path); }), menus_config(app, "arcade"));
        d->menus_->on_sound = [&app](const menu::SoundCall& call) { // (the effects alone: the music goes on)
            if (call.object != "sound" || call.method != "play" || call.args.empty()) return;
            if (audio::AppSound* sound = app.sound()) sound->menu().play(call.args[0].to_string());
        };
        d->painter_ = make_menu_painter(app); // (it measures the texts: before the project)
        d->menus_->boot();
        d->page_.install(*d->menus_);
        d->menus_->start_project(menu::DialogPage::kProject);
    } catch (const std::exception& error) {
        d->failed(app, error.what());
        return nullptr;
    }
    if (d->failed(app)) return nullptr;
    LOG_INFO("Dialog: \"%s\" (%d ms)", text.title.c_str(), int((SDL_GetTicksNS() - start) / 1000000));
    return d;
}

bool GameDialog::update(App& app, double dt) {
    try {
        send_menu_keys(*menus_, app.menu());
        if (app.menu().pressed(PadButton::Circle)) menus_->key(menu::Key::Cancel); // (as on the app's own pages)
        painter_->pointer(app, *menus_);
        time_ += dt;
        const menu::Runtime::Pad pad = menu_runtime_pad(app.menu_pad());
        for (int steps = take_sixtieths(time_); steps > 0 && !page_.answer && !menus_->finished(); --steps) menus_->set_pad(pad), menus_->update();
    } catch (const std::exception& error) {
        return !failed(app, error.what());
    }
    return !failed(app);
}

void GameDialog::render(Ui& ui) {
    const float scale = float(Ui::kHeight) / 480.0f;
    painter_->draw(*menus_, (ui.width() - 640 * scale) / 2, scale);
}

// Whether the script cannot ask, or stopped at an error (`why`: one told already).
bool GameDialog::failed(App& app, std::string why) {
    if (why.empty()) why = page_.failure;
    if (menus_)
        for (const std::string& line : menus_->log())
            if (why.empty() && (line.find("script error") != std::string::npos || line.find("stopped:") != std::string::npos)) why = line;
    if (why.empty()) return false;
    LOG_WARN("The game's dialog cannot be shown (%s): the app's own box is", why.c_str());
    failed_disc = app.disc();
    return true;
}

} // namespace gt4r
