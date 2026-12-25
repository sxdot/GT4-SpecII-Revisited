#include "gt4r/app/game_keyboard.h"

#include "gt4r/app/car_picker.h"
#include "gt4r/app/menu_page_drawer.h"
#include "gt4r/audio/app_sound.h"
#include "gt4r/menu/keyboard_look.h"
#include "gt4r/menu/lobby_page.h"

#include "app/text_keyboard.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>

namespace gt4r {

namespace {

using gt3r::TextKeyboard;
using Caps = std::vector<TextKeyboard::Cap>;
using menu::KeyboardKey;

KeyboardKey key_of(const TextKeyboard::Cap& cap) {
    switch (cap.key) {
    case TextKeyboard::kShift: return {KeyboardKey::Shift};
    case TextKeyboard::kSpace: return {KeyboardKey::Space};
    case TextKeyboard::kDelete: return {KeyboardKey::Delete};
    case TextKeyboard::kPaste: return {KeyboardKey::Paste};
    case TextKeyboard::kCancel: return {KeyboardKey::Cancel};
    case TextKeyboard::kDone: return {KeyboardKey::Done};
    default: return {KeyboardKey::Char, cap.c};
    }
}

class GameKeyboard : public gt3r::TextKeyboardLook {
public:
    explicit GameKeyboard(App& app) : app_(&app) {}

    int arrange(TextKeyboard::Layout layout, Caps& caps) override {
        const bool number = layout == TextKeyboard::Layout::Number;
        if (!ready() || !build(caps, number)) return 0;
        for (TextKeyboard::Cap& cap : caps) {
            const menu::KeyboardSpot s = menu::keyboard_spot(key_of(cap), number);
            cap.row = s.row, cap.rows = s.rows, cap.x = s.x / menu::kKeyboardPitch, cap.w = s.w / menu::kKeyboardPitch;
        }
        return menu::kKeyboardRows;
    }

    bool draw(Ui& ui, const std::string& title, const std::string& done, const std::string& text, bool upper, int focus, Caps& caps) override {
        // (Another keyboard, or another disc, since this one was arranged: its page again.)
        const bool number = std::none_of(caps.begin(), caps.end(), [](const TextKeyboard::Cap& c) { return c.key == TextKeyboard::kShift; });
        if (!ready() || !build(caps, number)) return false;
        show(title, done, text, upper, focus, caps);
        // As the menus' pages are drawn; larger under a finger.
        const float room = ui.height() - 24, scale = ui.touch() ? std::min({1.1f, (ui.width() - 24) / menu::kKeyboardW, room / menu::kKeyboardH}) : float(Ui::kHeight) / 480.0f;
        const float x = ui.width() / 2 - (menu::kKeyboardX + menu::kKeyboardW / 2) * scale;
        const float y = (room - menu::kKeyboardH * scale) / 2 - menu::kKeyboardY * scale;
        ui.fill(0, 0, ui.width(), ui.height(), Color{0, 0, 0, 150});
        drawer_->menu_frame = SDL_GetTicks() * 60 / 1000;
        drawer_->draw(*project_, *page_, x, y, scale, menu::kFocus); // (its text has the caret of one being typed)
        for (TextKeyboard::Cap& cap : caps) {
            const menu::KeyboardSpot s = menu::keyboard_spot(key_of(cap), number);
            cap.r = {x + (menu::kKeyboardX + s.x) * scale, y + (menu::kKeyboardY + s.y) * scale, s.w * scale, s.h * scale};
        }
        // (The buttons where the pages have their help line, in its place.)
        const float foot = ui.safe().bottom() - 24;
        ui.fill(0, foot, ui.width(), ui.height() - foot, Color{0, 0, 0, 255});
        ui.text_center(foot + 8, "{Cross}: type   {Square}: delete   {Start}: " + done + "   {Triangle}: cancel", colors::kText);
        return true;
    }

    void sound(const char* name) override {
        if (!app_) return;
        if (audio::AppSound* sound = app_->sound()) sound->menu().play(name);
    }

    void release() { app_ = nullptr, forget(); }

private:
    // The drawer for the disc that is open.
    bool ready() {
        if (!app_ || !app_->disc() || !app_->vfs() || !app_->disc()->info().specii) return forget(), false;
        if (disc_ != app_->disc()) forget(), disc_ = app_->disc();
        return !failed_;
    }
    void forget() { page_.reset(), layout_.reset(), project_.reset(), drawer_.reset(), keys_.clear(), disc_ = nullptr, failed_ = false; }

    bool build(const Caps& caps, bool number) {
        std::string keys;
        for (const TextKeyboard::Cap& cap : caps) keys += char('0' + cap.key), keys += cap.c;
        if (page_ && keys == keys_) return true;
        try {
            std::vector<KeyboardKey> all;
            for (const TextKeyboard::Cap& cap : caps) all.push_back(key_of(cap));
            gt3r::Vfs* vfs = app_->vfs();
            if (!drawer_) drawer_ = std::make_unique<PageDrawer>(*app_);
            // (The one page's pictures stay the project's: the drawer keeps their textures by them, so each page has a project and a drawer.)
            if (project_) drawer_ = std::make_unique<PageDrawer>(*app_);
            project_ = std::make_unique<menu::Project>(
                menu::keyboard_project([vfs](const std::string& path) { return vfs->read(path); }, menu::keyboard_layout(all, number), menus_config(*app_, "boot").language));
            for (const char* name : {"kboard_bg", "key", "key_OR", "shift", "shift_OR", "bsp", "bsp_OR", "enter", "enter_OR"})
                if (!project_->image(menu::kKeyboardPage, std::string("image/boot/") + name + ".png")) throw FormatError(std::string("no picture ") + name);
            layout_ = LiveWidget::build(project_->layout(), nullptr);
            page_ = layout_->child(menu::kKeyboardPage);
            keys_ = keys;
        } catch (const std::exception& e) {
            LOG_WARN("The game's keyboard cannot be shown (%s): the app's own is", e.what());
            page_.reset(), failed_ = true;
        }
        return page_ != nullptr;
    }

    void show(const std::string& title, const std::string& done, const std::string& text, bool upper, int focus, const Caps& caps) {
        const auto put = [](LiveWidget& w, const char* name, const std::string& s) { w.set_property(name, script::Value::string(menu::LobbyPage::plain(s))); };
        const std::shared_ptr<LiveWidget> board = page_->child("Keyboard"), input = board->child("input");
        put(*board->child("name"), "text", title);
        put(*input, "text", text);
        const float size = text.size() <= 20 ? 1.4f : std::max(0.75f, 1.4f * 20.0f / float(text.size()));
        for (const char* axis : {"scale_x", "scale_y"}) input->set_property(axis, script::Value::number(size));
        for (size_t i = 0; i < caps.size(); ++i) {
            const TextKeyboard::Cap& cap = caps[i];
            std::string words;
            switch (cap.key) {
            case TextKeyboard::kShift: words = "Caps"; break;
            case TextKeyboard::kSpace: words = "Space"; break;
            case TextKeyboard::kDelete: break; // (its picture's arrow)
            case TextKeyboard::kPaste: words = "Paste"; break;
            case TextKeyboard::kCancel: words = "Cancel"; break;
            case TextKeyboard::kDone: words = done; break;
            default: words = std::string(1, upper ? char(std::toupper(static_cast<unsigned char>(cap.c))) : cap.c); break;
            }
            const std::shared_ptr<LiveWidget> key = board->child("key_" + std::to_string(i));
            const bool chosen = int(i) == focus;
            for (const auto& [name, shown] : {std::pair{"bg", !chosen}, std::pair{"label", !chosen}, std::pair{"bgf", chosen}, std::pair{"labelf", chosen}})
                key->child(name)->set_property("visible", script::Value::integer(shown));
            put(*key->child("label"), "text", words), put(*key->child("labelf"), "text", words);
        }
    }

    App* app_;
    const Disc* disc_ = nullptr;
    std::unique_ptr<menu::Project> project_;
    std::unique_ptr<PageDrawer> drawer_;
    std::shared_ptr<LiveWidget> layout_, page_;
    std::string keys_; // the keys page_ has
    bool failed_ = false;
};

std::shared_ptr<GameKeyboard> kept;

} // namespace

void start_game_keyboard(App& app) {
    const char* e = std::getenv("GT4R_GAME_KEYBOARD");
    if (e && *e == '0') return;
    kept = std::make_shared<GameKeyboard>(app);
    TextKeyboard::look = kept;
}

void end_game_keyboard() {
    TextKeyboard::look.reset();
    if (kept) kept->release(); // (a screen's keyboard may hold it still)
    kept.reset();
}

} // namespace gt4r
