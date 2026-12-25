// The online lobby (online.h): the shared engine's lobby (app/online_lobby.h) with Gran Turismo 4's side on our lobby records
// (net/lobby.h, docs/specs/net.md "The lobby"). The courses are every course of the disc's lists that has a course file; the
// cars the disc's (the app's car picker) and the saved game's garage, an arcade car on the tires its player chooses; the
// rules the host's: laps, ghost cars, tire wear, boost, which cars may race (a power limit, garage cars, every car or each
// player's favorites) and the tire kinds allowed.
//
// A machine's readiness is its record's sequence (8: ready, with its car); the host's Start is its own record at 8 and the
// course wanted (Lobby::want_race): the race loads once every player is ready and every car races on every machine.

#include "gt4r/app/car_icon.h"
#include "gt4r/app/car_picker.h"
#include "gt4r/app/car_preview3d.h"
#include "gt4r/app/lobby_car_picker.h"
#include "gt4r/app/lobby_face.h"
#include "gt4r/app/online.h"
#include "gt4r/app/race_common.h"
#include "gt4r/app/track_preview.h"

#include "app/online_lobby.h"
#include "app/text_keyboard.h"
#include "base/config.h"
#include "base/log.h"
#include "gt4r/audio/app_sound.h"
#include "gt4r/menu/game.h"
#include "gt4r/menu/game_network.h"
#include "gt4r/menu/runtime.h"
#include "gt4r/menu/save_editor.h"
#include "gt4r/menu/text_table.h"
#include "gt4r/net/identity.h"
#include "gt4r/net/relay_directory.h"
#include "gt4r/app/presence.h"
#include "gt4r/net/presence_text.h"
#include "gt4r/net/mod_server.h"
#include "gt4r/net/spectate.h"
#include "net/join_link.h"
#include "net/socket.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <cstdlib>
#include <set>
#include <utility>

namespace gt4r {

namespace {

namespace rv = gt3r::net;

bool loopback_only() {
    const char* e = std::getenv("GT4R_NET_LOOPBACK");
    return e && *e && *e != '0';
}

class OnlineLobbyScreen : public Screen, public gt3r::OnlineLobby {
public:
    OnlineLobbyScreen(App& app, menu::Runtime& rt) : app_(app), rt_(rt) {
        available_ = online_setup(app);
        // The shared engine reads [online] server directly from config: a former default saved there becomes today's
        // before it fills the lobby's rows (online_server reads it so too).
        if (const std::optional<std::string> saved = app.config().get("online", "server"); saved && former_offered_server(*saved)) {
            app.config().set("online", "server", kOfferedServer);
            app.save_config();
        }
        net::Lobby& l = net::lobby();
        l.observe = [this](const rv::Event& e) { session_event(e); };
        const menu::GameState::Unit u = rt.game().power_unit();
        power_factor_ = u.factor, power_name_ = u.name ? u.name : "PS";
        online_power_unit(rt.game());
        read_disc(app);
        load_lobby_config("tsukuba");
        gt3r::IniDocument& cfg = app.config();
        auto number = [&](const char* key, int otherwise) { return std::atoi(cfg.get("online", key).value_or(std::to_string(otherwise)).c_str()); };
        limits_.max_power = u16(std::clamp(number("max_power", 0), 0, 1500));
        limits_.garage_cars = number("garage_cars", 1) != 0, limits_.any_car = number("any_car", 1) != 0;
        limits_.no_nitrous = number("no_nitrous", 0) != 0;
        limits_.tires = u16(number("allowed_tires", net::kAllTires) & net::kAllTires);
        limits_.cpu_tire = std::clamp(number("cpu_tire", -1), -1, net::kTireKinds - 1);
        rules_.tire_wear = number("tire_wear", 0) != 0;
        rules_.boost = std::clamp(number("boost", 0), 0, 2);
        lobby_name_ = cfg.get("online", "lobby_name").value_or("");
        lobby_private_ = number("lobby_private", 0) != 0;
        spectators_ = number("spectators", 1) != 0;
        l.allow_spectators(spectators_);
        player_limit_ = std::clamp(number("player_limit", net::kMaxLobbyPlayers), 2, net::kMaxLobbyPlayers);
        cpu_count_ = std::clamp(number("cpu_count", 0), 0, gt3r::net::kMaxCpuCars);
        choice_.label = cfg.get("online", "car").value_or(cars_ && !cars_->cars().empty() ? cars_->cars().front().label : std::string());
        choice_.paint = u8(std::clamp(number("paint", 0), 0, 127));
        choice_.automatic = cfg.get("online", "gearbox").value_or("at") != "mt";
        choice_.asm_on = number("asm", 1) != 0, choice_.tcs_on = number("tcs", 1) != 0;
        choice_.tire = std::clamp(number("tire", -1), -1, net::kTireKinds - 1);
        menu::driving_aids(rt.game(), choice_);
        if (cars_ && !cars_->find(choice_.label) && !cars_->cars().empty()) choice_.label = cars_->cars().front().label, choice_.paint = 0, choice_.tire = -1;
        cpu_choices_.reserve(size_t(gt3r::net::kMaxCpuCars));
        for (int i = 0; i < gt3r::net::kMaxCpuCars; ++i) {
            net::CarChoice cpu;
            cpu.label = cfg.get("online", "cpu_car_" + std::to_string(i + 1)).value_or(choice_.label);
            cpu.paint = u8(std::clamp(number(("cpu_paint_" + std::to_string(i + 1)).c_str(), 0), 0, 127));
            if (!cars_ || !cars_->find(cpu.label)) cpu.label = choice_.label, cpu.paint = 0;
            cpu_choices_.push_back(std::move(cpu));
        }
        search_.search(loopback_only());
        refresh_directory();
        if (!available_) status("This disc has no online races", true);
    }

    ~OnlineLobbyScreen() override {
        stop_watching();
        end_search();
        close_chat();
        if (directory_published_) net::relay_directory().withdraw();
        net::relay_directory().stop_browsing();
        net::Lobby& l = net::lobby();
        l.observe = {};
        l.end();
    }

    void update(App& app, double dt) override {
        if (!available_) {
            if (app.menu().pressed(PadButton::Triangle) || app.menu().pressed(PadButton::Circle) || app.menu().pressed(PadButton::Cross))
                app.pop();
            return;
        }
        if (playlist_) playlist_to(*playlist_, rt_.game().bgm_playlist); // (the last race's songs: the next one goes on from them)
        search_.poll();
        if (face_wanted(app)) return face_update(app, dt);
        if (name_typing_) {
            edit_lobby_name(app);
            gt3r::MenuInput none;
            lobby_update(none);
            return;
        }
        // Chat open (or opening): the lobby still polls and draws, but the pad and pointer are
        // the chat's, so typing never steers the lobby behind it.
        if (chat_frame(app)) {
            pointer_.clear();
            gt3r::MenuInput none;
            lobby_update(none);
        } else lobby_update(app.menu());
    }
    void render(App& app, Ui& ui) override {
        if (face_) return face_render(app, ui);
        // (Drawn once before the first update, which reads the menu pages: what is drawn here stays while they are read.)
        if (available_ && !face_tried_ && LobbyFace::wanted(app)) return ui.fill(0, 0, ui.width(), Ui::kHeight, {0, 0, 0});
        lobby_render(ui);
        if (page() == kPageLobby) draw_chat(ui);
        if (chat_keys_.is_open()) chat_keys_.draw(ui, chat_input_);
        if (name_typing_) {
            if (name_keys_.is_open()) name_keys_.draw(ui, lobby_name_);
            else ui.footer("Type the lobby name, Enter to finish, Esc to cancel");
        }
    }
    void on_event(App& app, const SDL_Event& e) override {
        if (name_typing_) {
            if (e.type == SDL_EVENT_TEXT_INPUT) name_keys_.close(); // a real keyboard types: ours is not needed
            if (name_keys_.is_open()) return pointer_.event(e);
            const gt3r::TextKeyboard::Result r = gt3r::text_field_event(e, lobby_name_, false);
            if (r != gt3r::TextKeyboard::Result::None) name_typed_ = r;
            return;
        }
        if (face_ ? face_event(app, e) : chat_event(e)) return;
        lobby_event(app.menu(), e);
    }
    // The menu pages are the game's own pictures: they take the picture's shape, as its menus do.
    bool follows_aspect() const override { return face_ != nullptr; }
    bool holds_dynamic_resolution() const override { return face_ != nullptr; }
    bool presence(App&, net::PresenceText& t) override {
        const rv::Session& s = net::lobby().session();
        t.details = "Online battle";
        t.state = page() == kPageStart || !s.joined() ? "Finding a lobby" : s.is_host() ? "Hosting" : "Waiting for the race";
        if (page() != kPageStart && s.joined())
            t.party_size = int(s.players().size()), t.party_max = s.is_host() ? player_limit_ : net::lobby().host_member().player_limit;
        return true;
    }
    gt3r::TouchLayout touch_layout() const override { return keyboard_open() || chat_open_ || (face_ && face_typing()) ? gt3r::TouchLayout::None : gt3r::TouchLayout::Menu; }
    // Joining from Discord (app/presence.h).
    std::optional<std::string> take_discord_join() override {
        if (!directory_join_.empty()) {
            std::string join = std::move(directory_join_);
            directory_join_.clear();
            return join;
        }
        std::optional<std::string> join = discord_status().take_join();
        if (join && net::is_watch_link(*join)) { // (a link to watch, opened while the lobby is)
            std::string server, code;
            if (gt3r::net::parse_join_link(*join, server, code)) net::request_watch({server, code, true});
            return std::nullopt;
        }
        return join;
    }

private:
    struct Page {
        enum : int { Courses = kFirstSidePage, CarRules, Tires, InternetLobbies, CpuCars, ViewCars, ViewTrack };
    };
    // Our rows of the lobby page.
    enum Row { kLobby, kWear, kBoost, kPlayerLimit, kCpuCars, kViewCars, kCarRules, kAllowedTires, kCar, kColor, kTires, kGearbox, kAsm, kTcs, kSpectators };
    // The car rules' page.
    enum RulesRow { kRPower, kRGarage, kRNitrous, kRAnyCar, kRCpuTires, kRBack, kRRows };
    // The allowed tires' page: a row per kind, then these.
    enum TiresRow { kTAll = net::kTireKinds, kTBack, kTRows };
    // Garage cars on the Change car row: their place in garage_, or -1 for the disc car.
    static constexpr int kDiscCar = -1;

    // ---- The disc and the saved game.

    void read_disc(App& app) {
        try {
            cars_ = CarCatalog::of(app);
        } catch (const std::exception& e) {
            LOG_WARN("Online: the cars: %s", e.what());
        }
        garage_ = menu::garage_choices(rt_);
        // The tires' names: the race's words in the game's language (rtext/race<language>.rt2, as the race display's).
        if (gt3r::Vfs* vfs = app.vfs())
            for (const std::string& region : {app.disc()->info().language, std::string("US"), std::string("GB"), std::string("JP")})
                if (const std::optional<Bytes> t = vfs->read("rtext/race" + region + ".rt2"); t && menu::TextTable::is_table(*t)) {
                    words_.emplace(menu::TextTable::parse(*t));
                    break;
                }
        favorites_ = merged_favorites(app.config(), rt_.game().favorite_cars); // the saved game's and the picker's marks
        // Every course of the disc's lists that has a course file (Quick race's Arcade list), whatever the saved game has open.
        std::vector<gt3r::LobbyCourse> courses;
        std::set<std::string> seen;
        try {
            gt3r::Vfs* vfs = app.vfs();
            menu::SaveEditor editor([vfs](const std::string& path) { return vfs->read(path); }, menus_config(app, "boot"));
            editor.start(menu::GameState{});
            for (const menu::SaveEditor::Course& c : editor.courses())
                // (ss_*: Photo Travel's locations, scenery for photos with no race line: not online courses)
                if (c.label.rfind("ss_", 0) != 0 && seen.insert(c.label).second && vfs->exists("crs/" + c.label))
                    courses.push_back({c.label, can_show(c.name) && !c.name.empty() ? c.name : c.label});
        } catch (const std::exception& e) {
            LOG_WARN("Online: the courses: %s", e.what());
        }
        // Courses with a course file that the disc's lists leave out: Valencia (Tourist Trophy's
        // course; Spec II's arcade list has it commented out). The course travels by label, so a
        // build without this line still races it when the host picks it.
        // Placed after the course it follows in Spec II's own list (course_define.ad: sarthe, sarthe_old,
        // tt_valencia), else last; named so a search or the A-Z sort finds it under V.
        struct Extra {
            const char *label, *name, *after;
        };
        static constexpr Extra kExtraCourses[] = {
            {"tt_valencia", "Valencia (Ricardo Tormo)", "sarthe_old"},
        };
        for (const Extra& x : kExtraCourses) {
            if (!seen.insert(x.label).second || !app.vfs() || !app.vfs()->exists(std::string("crs/") + x.label)) continue;
            auto at = std::find_if(courses.begin(), courses.end(), [&](const gt3r::LobbyCourse& c) { return c.label == x.after; });
            courses.insert(at == courses.end() ? at : at + 1, {x.label, x.name});
        }
        int photos = 0;
        for (const gt3r::LobbyCourse& c : courses) photos += track_.has_photo_file(app, c.label);
        LOG_INFO("Online: %zu courses, %d with a course photo on the disc", courses.size(), photos);
        // (Hidden audit: GT4R_COURSE_AUDIT=<path> writes one TSV row per course, to check the
        // course select's filter/sort figures against the disc. Once, here at construction.)
        if (const char* audit = std::getenv("GT4R_COURSE_AUDIT"); audit && *audit) {
            auto clean = [](std::string s) {
                for (char& ch : s)
                    if (ch == '\t' || ch == '\n' || ch == '\r') ch = ' ';
                return s;
            };
            std::string tsv = "index\tlabel\tname\tlength_m\thas_photo_file\tinfo.map\tinfo.photo\tinfo.framed";
            for (const char* pic : {"map", "photo", "logo", "thumb"})
                for (const char* field : {"tex_w", "tex_h", "layout_w", "layout_h", "src_x", "src_y", "src_w", "src_h"})
                    tsv += "\t" + std::string(pic) + "." + field;
            tsv += "\n";
            for (size_t i = 0; i < courses.size(); ++i) {
                const gt3r::LobbyCourse& c = courses[i];
                const TrackPreview::Info info = track_.info(app, c.label);
                char tail[128];
                std::snprintf(tail, sizeof tail, "\t%.2f\t%d\t%d\t%d\t%d", double(track_.length_m(app, c.label)),
                              int(track_.has_photo_file(app, c.label)), int(info.map), int(info.photo), int(info.framed));
                tsv += std::to_string(i) + "\t" + clean(c.label) + "\t" + clean(c.name) + tail;
                for (const TrackPreview::PicDims& d : {info.map_dims, info.photo_dims, info.logo_dims, info.thumb_dims}) {
                    char dims[256];
                    std::snprintf(dims, sizeof dims, "\t%d\t%d\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f\t%.1f", d.tex_w, d.tex_h,
                                  double(d.layout_w), double(d.layout_h), double(d.src.x), double(d.src.y),
                                  double(d.src.w), double(d.src.h));
                    tsv += dims;
                }
                tsv += "\n";
            }
            const bool wrote =
                gt3r::write_host_file(audit, ByteSpan(reinterpret_cast<const u8*>(tsv.data()), tsv.size()));
            LOG_INFO("Online: course audit %s: %s (%zu courses)", wrote ? "written" : "FAILED", audit, courses.size());
        }
        set_courses(std::move(courses));
    }

    // ---- The lobby's side (app/online_lobby.h).

    gt3r::IniDocument& config() override { return app_.config(); }
    void save_config() override { app_.save_config(); }
    SDL_Window* window() const override { return SDL_GetRenderWindow(app_.renderer()); }
    bool game_keyboard() const override { return !Ui::prompts_keyboard() || app_.touch_ui(); }
    void leave_screen() override {
        if (face_) face_exit_ = true; // (popped once its pages have faded out)
        else app_.pop();
    }
    std::string start_hint() const override { return "Race other copies over the local network or the internet"; }
    u16 default_port() const override { return net::kLanPort; }
    std::string default_server() const override { return online_server(app_.config()); }
    std::string suggested_server() const override { return kOfferedServer; }
    bool has_lobby_browser() const override { return true; }
    std::string lobby_browser_value() const override {
        const std::string& error = net::relay_directory().error();
        if (!error.empty()) return "Refresh public lobby list";
        const int total = net::relay_directory().total();
        return total ? std::to_string(total) + " active" : "Scan and join public lobbies";
    }
    void open_lobby_browser() override {
        internet_offset_ = 0;
        internet_note_.clear();
        internet_sel_ = 0;
        refresh_directory();
        open_page(Page::InternetLobbies);
    }
    bool page_without_session() const override { return page() == Page::InternetLobbies; }
    std::string default_name() const override { return net::online_name(std::nullopt); }
    void clean_name(std::string& name) const override { name = net::online_name(name); }
    std::string join_address(const std::string& address) const override {
        return address.find(':') == std::string::npos ? address + ":" + std::to_string(port_) : address;
    }
    // The lobbies found on the local network, after the relay server.
    std::vector<gt3r::LobbyRow> start_rows() override {
        found_.clear();
        const std::string disc = app_.disc() ? net::online_disc(app_.disc()->info()).value_or(rv::OnlineDisc{}).id : std::string();
        for (const net::FoundLobby& f : search_.found())
            if (f.disc == disc && found_.size() < 3) found_.push_back(f);
        std::vector<gt3r::LobbyRow> rows;
        for (size_t i = 0; i < found_.size(); ++i)
            rows.push_back(gt3r::lobby_row_of(int(i), "Join " + found_[i].name + "'s lobby",
                                              std::to_string(found_[i].players) + " of " + std::to_string(found_[i].limit) +
                                                  (found_[i].open ? "" : ", racing"),
                                              true, false));
        return rows;
    }
    void start_row_action(int id, int h) override {
        if (h) return;
        if (id < 0 || size_t(id) >= found_.size()) return;
        address_ = found_[size_t(id)].address;
        join();
    }
    // The host's session on the first free of four ports.
    bool open_host(u16 port, std::string* error) override {
        for (int i = 0; i < 4; ++i)
            if (net::lobby().session().host(u16(port + i), name_, "", 0, error)) return true;
        return false;
    }
    void session_opened(bool host) override {
        net::Lobby& l = net::lobby();
        l.begin(name_);
        ready_ = starting_ = false;
        if (host) settings_changed();
        l.enter_sync();
        announce();
    }

    void poll_session() override {
        net::Lobby& l = net::lobby();
        if (watch_frame()) return;
        l.poll(); // (its events come to session_event through Lobby::observe)
        if (l.closed()) {
            l.end();
            return;
        }
        if (std::optional<net::OnlineRace> online = l.take_race()) race(std::move(*online));
        if (l.take_left_out()) status("The race started without you (you were not ready): wait here for the next one", true);
    }
    void side_frame() override {
        // A session that ended (closed by its host or lost) leaves the list at once: the directory would otherwise
        // keep sending its last listing, a lobby nobody can join ("no session with that code").
        if (!net::lobby().host()) net::relay_directory().withdraw(), directory_published_ = false;
        net::relay_directory().poll();
        // The local network's lobbies are found while the host's is open.
        net::Lobby& l = net::lobby();
        if (l.host() && cpu_count_ > cpu_limit()) {
            cpu_count_ = cpu_limit();
            settings_changed();
            remember();
        }
        const bool answers = l.host() && !lobby_private_ && !l.session().via_server(); // (private: not on the LAN list either)
        if (answers && !discovery_.open()) discovery_.host(loopback_only());
        if (!answers && discovery_.open()) discovery_.close();
        if (answers) {
            net::Discovery::Answer a;
            a.port = l.session().port(), a.name = lobby_name_.empty() ? l.name(0) : lobby_name_;
            a.disc = net::online_disc(app_.disc()->info()).value_or(rv::OnlineDisc{}).id;
            a.players = l.count(), a.limit = l.host_member().player_limit, a.open = l.session().in_lobby();
            discovery_.poll(a);
        }
        publish_directory();
        // The host's tire rule changed: our car onto tires it allows, when it has some.
        if (l.active() && l.heard(0)) {
            const u16 mask = l.host_member().limits.tires;
            if (mask != tires_rule_seen_) {
                tires_rule_seen_ = mask;
                if (onto_allowed_tires()) announce();
            }
        }
        // (Scripted runs: GT4R_LOBBY_CODEFILE=<file> gets the host's code.)
        if (static const char* code_file = std::getenv("GT4R_LOBBY_CODEFILE"); code_file && *code_file && !code_written_ && l.host() &&
                                                                               !l.session().code().empty()) {
            const std::string code = l.session().code();
            code_written_ = gt3r::write_host_file(code_file, ByteSpan(reinterpret_cast<const u8*>(code.data()), code.size()));
        }
    }
    void back_from_race() override {
        net::Lobby& l = net::lobby();
        if (watch_) { // (a race watched: the next one waited for, unless this one was left or lost)
            watch_->poll();
            status("", false);
            open_page(Page::InternetLobbies);
            if (watch_->state() == net::Spectator::State::Failed) return watch_failed(watch_->error());
            if (watch_->ended(watched_round_).empty()) stop_watching(), refresh_directory();
            return;
        }
        l.end_race();
        ready_ = starting_ = false;
        status("", false); // ("Starting the race..." and the like were the race's: back in the lobby, none)
        if (!l.active()) return;
        l.enter_sync();
        announce();
        publish_directory();
    }

    void open_course_page() override {
        // The filter/sort as last left; the pick on the chosen course when it is in view, else first.
        rebuild_course_view(course_sel_, 0);
        course_top_ = std::max(0, course_pick_ - 8);
        open_page(Page::Courses);
    }
    void settings_changed() override {
        rules_.laps = laps_, rules_.ghost_ping_ms = ghost_ms_;
        net::Lobby& l = net::lobby();
        if (l.host()) {
            cpu_count_ = std::min(cpu_count_, cpu_limit());
            std::vector<net::CarChoice> lineup(cpu_choices_.begin(), cpu_choices_.begin() + std::min(cpu_count_, int(cpu_choices_.size())));
            // The CPU tires rule: each CPU car on that kind where its car can have it, else on its own.
            for (net::CarChoice& cpu : lineup) {
                cpu.tire = -1;
                if (limits_.cpu_tire >= 0 && l.tire_choices) {
                    const std::vector<int> ok = l.tire_choices(cpu);
                    if (std::find(ok.begin(), ok.end(), limits_.cpu_tire) != ok.end()) cpu.tire = limits_.cpu_tire;
                }
            }
            if (l.digest_car)
                for (net::CarChoice& cpu : lineup) cpu.digest = l.digest_car(cpu);
            l.set_cpu_cars(std::move(lineup));
        }
        announce();
    }
    std::string shown_course() const override { return net::lobby().host_member().course; }
    int shown_laps() const override { return net::lobby().host_member().rules.laps; }
    u16 shown_ghost_ms() const override {
        return u16(net::lobby().host() ? ghost_ms_ : net::lobby().host_member().rules.ghost_ping_ms);
    }

    Layout lobby_layout() const override { return {{kCpuCars, kViewCars, kLobby}, {kWear, kBoost, kPlayerLimit, kSpectators, kCarRules, kAllowedTires}, {kCar, kColor, kTires, kGearbox, kAsm, kTcs}}; }

    gt3r::LobbyRow lobby_row(int id) override {
        net::Lobby& l = net::lobby();
        const bool host = l.host();
        const net::RaceRules& rules = host ? rules_ : l.host_member().rules;
        static const char* const kBoostNames[] = {"None", "Weak", "Strong"};
        gt3r::LobbyRow r;
        switch (id) {
        case kLobby: {
            const std::string name = name_typing_ ? lobby_name_ + "_" : shown_lobby_name();
            r = gt3r::lobby_row_of(kLobby, "Lobby", Ui::clip(name, 100) + (host ? (lobby_private_ ? "  Private" : "  Public") : ""), host, host,
                                   !host ? "Named by the host"
                                   : lobby_private_ ? "{Cross}: rename   {Left/Right}: make public (private: code only)"
                                                    : "{Cross}: rename   {Left/Right}: make private (code only)");
            break;
        }
        case kSpectators:
            r = gt3r::lobby_row_of(kSpectators, "Spectators", !host ? "Set by the host" : spectators_ ? "Allowed" : "Not allowed", host, host,
                                   host ? "Others may watch your races. Only your connection sends a little more" : "");
            break;
        case kWear: r = gt3r::lobby_row_of(kWear, "Tire wear", rules.tire_wear ? "On" : "Off", host, host); break;
        case kBoost:
            r = gt3r::lobby_row_of(kBoost, "Boost", kBoostNames[std::clamp(rules.boost, 0, 2)], host, host);
            break;
        case kPlayerLimit: {
            const int limit = host ? player_limit_ : l.host_member().player_limit;
            r = gt3r::lobby_row_of(kPlayerLimit, "Player limit", std::to_string(limit) + " players", host, host,
                                   host ? "Maximum human players, including you" : "Set by the host");
            break;
        }
        case kCpuCars: {
            const int count = host ? cpu_count_ : int(l.session().settings().cpu.size());
            const int limit = host ? cpu_limit() : count;
            r = gt3r::lobby_row_of(kCpuCars, host ? "CPU cars" : "CPU lineup",
                                   std::to_string(count) + " / " + std::to_string(std::max(count, limit)), true, host && limit > 0,
                                   host ? "{Left/Right}: set count   {Cross}: choose CPU cars" : "{Cross}: view the host's CPU lineup");
            r.opens = true;
            break;
        }
        case kViewCars: {
            const int cars = l.count() + int(l.session().settings().cpu.size());
            r = gt3r::lobby_row_of(kViewCars, "View cars & track", std::to_string(cars) + (cars == 1 ? " car" : " cars"), true, false,
                                   "{Cross}: see everyone's car in 3D and the track");
            r.opens = true;
            break;
        }
        case kCarRules:
            r = gt3r::lobby_row_of(kCarRules, "Car rules", limits_text(host ? limits_ : l.host_member().limits), true, false,
                                   host ? "{Cross}: edit car rules" : "{Cross}: view car rules");
            r.opens = true;
            break;
        case kAllowedTires:
            r = gt3r::lobby_row_of(kAllowedTires, "Allowed tires", tire_rule_text(host ? limits_.tires : l.host_member().limits.tires), true, false,
                                   host ? "{Cross}: choose the tires allowed" : "{Cross}: view the tires allowed");
            r.opens = true;
            break;
        case kCar: {
            const std::string problem = ready_problem();
            r = gt3r::lobby_row_of(kCar, "Change car", car_text(), !ready_, !ready_,
                                   !problem.empty()              ? problem
                                   : ready_                      ? "Unready to change your car"
                                   : usable_garage().empty() ? "{Cross}: choose a car"
                                                             : "{Cross}: choose a car   {Left/Right}: your garage's cars");
            r.hint_color = problem.empty() ? colors::kDim : colors::kBad;
            break;
        }
        case kColor: {
            const std::vector<CarCatalog::Paint>* paints = paints_of(choice_.label);
            const std::string name = paints && choice_.paint < paints->size() ? (*paints)[choice_.paint].name : std::string();
            if (choice_.garage) r = gt3r::lobby_row_of(kColor, "Color", name.empty() ? "The garage car's" : name, false, false);
            else
                r = gt3r::lobby_row_of(kColor, "Color",
                                       (name.empty() ? "" : name + "  ") + std::to_string(choice_.paint + 1) + " of " +
                                           std::to_string(paints ? paints->size() : 1),
                                       !ready_, !ready_);
            r.indent = 26;
            break;
        }
        case kTires: {
            const std::array<int, 2> t = our_tires();
            std::string value = t[0] >= 0 ? tire_name(t[0]) : "-";
            if (t[1] >= 0 && t[1] != t[0]) value += " / " + tire_name(t[1]) + " (rear)";
            const bool allowed = tires_allowed(t, l.host_member().limits.tires);
            const bool open = !ready_ && !choice_.garage;
            r = gt3r::lobby_row_of(kTires, "Tires", value, open, open,
                                   choice_.garage ? "A garage car races on the tires it has"
                                   : !allowed     ? "The host does not allow these tires"
                                   : ready_       ? "Unready to change your tires"
                                                  : "{Left/Right}: the tires the host allows for your car");
            r.hint_color = allowed ? colors::kDim : colors::kBad;
            break;
        }
        case kGearbox: r = gt3r::lobby_row_of(kGearbox, "Transmission", choice_.automatic ? "Automatic" : "Manual", true, true); break;
        case kAsm: r = gt3r::lobby_row_of(kAsm, "Stability (ASM)", choice_.asm_on ? "On" : "Off", true, true); break;
        case kTcs: r = gt3r::lobby_row_of(kTcs, "Traction (TCS)", choice_.tcs_on ? "On" : "Off", true, true); break;
        default: break;
        }
        return r;
    }

    void row_action(int id, int h, bool cross) override {
        net::Lobby& l = net::lobby();
        const bool host = l.host();
        switch (id) {
        case kWear:
            if (!host || (!h && !cross)) return;
            rules_.tire_wear = !rules_.tire_wear;
            settings_changed();
            break;
        case kSpectators:
            if (!host || (!h && !cross)) return;
            spectators_ = !spectators_;
            l.allow_spectators(spectators_);
            publish_directory();
            remember();
            break;
        case kLobby:
            if (!host) return;
            if (cross) return ask_lobby_name();
            if (!h) return;
            lobby_private_ = !lobby_private_;
            status(lobby_private_ ? "Private: hidden from the lobby list, players join with the code" : "Public: shown in the lobby list", false);
            publish_directory();
            remember();
            break;
        case kBoost:
            if (!host || !h) return;
            rules_.boost = std::clamp(rules_.boost + (h > 0 ? 1 : -1), 0, 2);
            settings_changed();
            break;
        case kPlayerLimit: {
            // Every count from 2 to 16 racers, odd numbers included (the engine's lobby holds
            // 16 players and a race 32 cars: net/protocol.h), wrapping at both ends.
            if (!host || !h) return;
            player_limit_ += h > 0 ? 1 : -1;
            if (player_limit_ > net::kMaxLobbyPlayers) player_limit_ = 2;
            if (player_limit_ < 2) player_limit_ = net::kMaxLobbyPlayers;
            settings_changed();
            remember();
            break;
        }
        case kCpuCars:
            if (cross) { cpu_sel_ = 0; open_page(Page::CpuCars); return; }
            if (!host || !h) return;
            cpu_count_ = std::clamp(cpu_count_ + (h > 0 ? 1 : -1), 0, cpu_limit());
            settings_changed();
            remember();
            break;
        case kViewCars:
            if (!cross) return;
            view_top_ = 0;
            open_page(Page::ViewCars);
            break;
        case kCarRules:
            if (!cross) return;
            rules_sel_ = 0;
            open_page(Page::CarRules);
            break;
        case kAllowedTires:
            if (!cross) return;
            tires_sel_ = 0;
            open_page(Page::Tires);
            break;
        case kCar: {
            if (ready_) return;
            if (cross) return open_car_picker();
            if (!h) return;
            // Left / Right: the disc car, then the garage's cars.
            const std::vector<int> garage = usable_garage();
            if (garage.empty()) return;
            const int n = int(garage.size()) + 1;
            int at = 0;
            for (int k = 0; k < int(garage.size()); ++k)
                if (garage_at_ == garage[size_t(k)]) at = k + 1;
            at = (at + (h > 0 ? 1 : -1) + n) % n;
            take_garage(at == 0 ? kDiscCar : garage[size_t(at - 1)]);
            announce();
            break;
        }
        case kColor: {
            if (ready_ || choice_.garage || !h) return;
            const std::vector<CarCatalog::Paint>* paints = paints_of(choice_.label);
            const int n = paints ? std::max(1, int(paints->size())) : 1;
            choice_.paint = u8((choice_.paint + (h > 0 ? 1 : -1) + n) % n);
            disc_paint_ = choice_.paint;
            announce();
            break;
        }
        case kTires: {
            if (ready_ || choice_.garage || !h) return;
            const std::vector<int> ok = allowed_tire_choices(l.host_member().limits.tires);
            if (ok.empty()) return status("The host allows none of this car's tires", true);
            const int now = our_tires()[0];
            int k = int(std::find(ok.begin(), ok.end(), now) - ok.begin());
            k = k >= int(ok.size()) ? (h > 0 ? 0 : int(ok.size()) - 1) : (k + (h > 0 ? 1 : -1) + int(ok.size())) % int(ok.size());
            choice_.tire = ok[size_t(k)];
            announce();
            remember();
            break;
        }
        case kGearbox:
            if (!h && !cross) return;
            choice_.automatic = !choice_.automatic;
            announce();
            break;
        case kAsm:
        case kTcs:
            if (!h && !cross) return;
            (id == kAsm ? choice_.asm_on : choice_.tcs_on) ^= true;
            announce();
            break;
        default: break;
        }
    }

    void draw_row_extra(Ui& ui, int id, float y, float value_x, bool arrows) override {
        if (id != kColor) return;
        if (const std::vector<CarCatalog::Paint>* paints = paints_of(choice_.label); paints && choice_.paint < paints->size()) {
            const std::array<u8, 3>& c = (*paints)[choice_.paint].rgb;
            gt3r::draw_paint_chip(ui, value_x + (arrows ? 12 : 0), y - 1, 18, 9, u32(c[0]) | u32(c[1]) << 8 | u32(c[2]) << 16, false);
        }
    }
    std::string car_warning() override { return net::lobby().session().joined() ? ready_problem() : ""; }
    std::string car_card_name() const override { return car_text(); }
    // The COURSE card: the host's course photo beside the YOUR CAR card (track_preview.h), its
    // map when the disc has no photo for it. It follows the host's course as it changes.
    void draw_course_card(Ui&, const std::string& label, const SDL_FRect& view) override {
        if (!track_.draw_photo(app_, label, view)) (void)track_.draw(app_, label, view);
    }
    // The YOUR CAR card: the chosen car's disc picture, with its real 3D showroom model over it once
    // built (car_preview3d.h; a garage car in its paint, without its fitted wing/wheel).
    void draw_car_card(Ui&, const SDL_FRect& view) override {
        if (choice_.label.empty()) return;
        const float pic_h = view.h, pic_w = pic_h * 5.0f / 3.0f;
        if (!card_preview_.draw(app_, choice_.label, choice_.paint, view))
            (void)card_icon_.draw_scaled(app_, choice_.label, view.x + (view.w - pic_w) / 2, view.y, pic_h);
    }

    gt3r::RosterCar roster_car(const rv::Player& p) override {
        net::Lobby& l = net::lobby();
        gt3r::RosterCar out;
        const int i = index_of(p.id);
        if (i < 0) return out;
        const net::Member& m = l.member(i);
        if (!m.choice) {
            out.text = l.heard(i) ? "Choosing a car" : "Joining";
            return out;
        }
        out.text = (m.choice->garage ? "Garage: " : "") + (cars_ ? cars_->name(m.choice->label) : m.choice->label);
        if (const std::vector<CarCatalog::Paint>* paints = paints_of(m.choice->label); paints && m.choice->paint < paints->size()) {
            const std::array<u8, 3>& c = (*paints)[m.choice->paint].rgb;
            out.rgb = u32(c[0]) | u32(c[1]) << 8 | u32(c[2]) << 16;
        }
        out.blocked = !l.car_problem(i).empty();
        return out;
    }

    // Readiness: our record's sequence.
    bool my_ready() const override { return ready_ && !net::lobby().host(); }
    void set_my_ready(bool ready) override {
        ready_ = ready;
        announce();
    }
    bool player_ready(const rv::Player& p) const override {
        net::Lobby& l = net::lobby();
        const int i = index_of(p.id);
        return i >= 0 && l.member(i).sequence >= 8 && l.member(i).choice && l.member(i).sync == l.round();
    }
    bool everyone_ready() const override {
        net::Lobby& l = net::lobby();
        if (l.count() < 2) return false;
        for (int i = 1; i < l.count(); ++i)
            if (const rv::Player* p = l.session().player(l.id_of(i)); !p || !player_ready(*p)) return false;
        return true;
    }
    void start() override {
        starting_ = true;
        announce();
        net::lobby().want_race(course_label());
        status("Starting the race...", false);
    }
    std::string start_problem() override {
        net::Lobby& l = net::lobby();
        for (int i = 0; i < l.count(); ++i)
            if (const std::string why = l.car_problem(i); !why.empty())
                return (i == l.my_index() ? std::string("Your car") : l.name(i) + "'s car") + ": " + why;
        return l.cpu_problem();
    }
    std::string ready_problem() const override {
        net::Lobby& l = net::lobby();
        if (choice_.label.empty()) return "no car chosen";
        if (!l.host_member().limits.any_car && !choice_.garage &&
            std::find(favorites_.begin(), favorites_.end(), choice_.label) == favorites_.end())
            return "the host allows each player's favorites alone";
        if (std::string why = l.patch_problem(choice_.label); !why.empty()) return why;
        return l.check_car ? l.check_car(with_digest(), l.host_member().limits) : std::string();
    }
    std::string remote_problem() const override {
        net::Lobby& l = net::lobby();
        for (int i = 0; i < l.count(); ++i)
            if (i != l.my_index())
                if (const std::string why = l.car_problem(i); !why.empty()) return l.name(i) + "'s car: " + why;
        return l.remote_cpu_problem();
    }


    // ---- The lobby's name (the lobby list's; the host's name when none) and whether it is listed.

    static constexpr size_t kLobbyNameMax = 32; // the directory's (relay_directory.cpp)
    std::string shown_lobby_name() const {
        net::Lobby& l = net::lobby();
        if (!l.host()) return l.host_member().lobby_name.empty() ? l.name(0) + "'s lobby" : l.host_member().lobby_name;
        return lobby_name_.empty() ? l.name(0) + "'s lobby" : lobby_name_;
    }
    void ask_lobby_name() {
        name_typing_ = true, name_typing_started_ = false, name_typed_ = gt3r::TextKeyboard::Result::None;
        name_backup_ = lobby_name_;
        if (game_keyboard()) name_keys_.open("Lobby name", "OK", false);
    }
    void edit_lobby_name(App& app) {
        if (!name_typing_started_) {
            name_typing_started_ = true;
            name_window_ = SDL_GetRenderWindow(app.renderer());
            gt3r::start_text_input(name_window_, game_keyboard());
            return; // (the press that opened it is not its first key)
        }
        gt3r::TextKeyboard::Result r = std::exchange(name_typed_, gt3r::TextKeyboard::Result::None);
        if (name_keys_.is_open())
            if (const gt3r::TextKeyboard::Result pressed = name_keys_.update(app.menu(), app_.pointer(), lobby_name_);
                pressed != gt3r::TextKeyboard::Result::None)
                r = pressed;
        if (lobby_name_.size() > kLobbyNameMax) lobby_name_.resize(kLobbyNameMax);
        if (r == gt3r::TextKeyboard::Result::None) return;
        name_typing_ = false;
        name_keys_.close();
        gt3r::stop_text_input(name_window_), name_window_ = nullptr;
        app.menu().suppress();
        if (r == gt3r::TextKeyboard::Result::Cancel) lobby_name_ = name_backup_;
        while (!lobby_name_.empty() && lobby_name_.back() == ' ') lobby_name_.pop_back();
        while (!lobby_name_.empty() && lobby_name_.front() == ' ') lobby_name_.erase(0, 1);
        if (!can_show(lobby_name_)) lobby_name_.clear();
        settings_changed(); // (to the players in the lobby, and the lobby list)
        remember();
    }

    // ---- Lobby chat: a big box at the bottom of the room (net/lobby.h carries the messages).
    // T or Select (or a tap on the CHAT chip) opens it; Esc or Triangle closes it. Type and
    // Enter sends; the quick messages are a tap, or L1/R1 to choose and Cross to send on a pad;
    // Square opens the on-screen keyboard where there is no real one. While it is closed, new
    // messages preview above the chip for a few seconds and the chip counts the unread.

    static constexpr gt3r::UiRect kChatPanel{16, 204, 608, 136};
    static constexpr gt3r::UiRect kChatChip{258, 1, 124, 18}; // top centre, in the header bar: clear of the lobby's rows and cards
    static constexpr const char* kQuickMessages[] = {"Ready?", "GG", "One more lap", "Wait"};
    static constexpr int kQuickCount = 4, kChatVisible = 6;

    gt3r::UiRect quick_rect(int i) const {
        float x = kChatPanel.x + 8;
        for (int k = 0; k < i; ++k) x += Ui::text_width(kQuickMessages[k]) + 27;
        return {x, kChatPanel.bottom() - 46, Ui::text_width(kQuickMessages[i]) + 20, 21};
    }
    gt3r::UiRect chat_input_rect() const { return {kChatPanel.x + 8, kChatPanel.bottom() - 22, kChatPanel.w - 16 - 66, 19}; }
    gt3r::UiRect chat_send_rect() const { return {kChatPanel.right() - 66, kChatPanel.bottom() - 22, 58, 19}; }
    gt3r::UiRect chat_close_rect() const { return {kChatPanel.right() - 30, kChatPanel.y + 2, 26, 17}; }
    // History scroll buttons (touch has no L2/R2 or wheel): older above, newest below.
    gt3r::UiRect chat_scroll_up_rect() const { return {kChatPanel.right() - 28, kChatPanel.y + 24, 22, 20}; }
    gt3r::UiRect chat_scroll_down_rect() const { return {kChatPanel.right() - 28, kChatPanel.y + 48, 22, 20}; }
    gt3r::UiRect chat_history_rect() const { return {kChatPanel.x, kChatPanel.y + 20, kChatPanel.w - 34, 66}; }
    static gt3r::UiRect inflated(gt3r::UiRect r, float d) { return {r.x - d, r.y - d, r.w + 2 * d, r.h + 2 * d}; }

    // Pad focus in the open chat: the quick messages (0..3), the input line, Send, the close X.
    enum ChatFocus { kFocusInput = kQuickCount, kFocusSend, kFocusClose };
    gt3r::UiRect chat_focus_rect(int f) const {
        if (f < kQuickCount) return quick_rect(f);
        return f == kFocusInput ? chat_input_rect() : f == kFocusSend ? chat_send_rect() : chat_close_rect();
    }
    void open_chat() {
        chat_focus_ = chat_quick_;
        chat_open_ = true, chat_open_request_ = false, chat_unread_ = 0, chat_scroll_ = 0;
        chat_window_ = SDL_GetRenderWindow(app_.renderer());
        gt3r::start_text_input(chat_window_, game_keyboard());
    }
    void close_chat() {
        if (!chat_open_) return;
        chat_open_ = false, chat_open_request_ = false;
        chat_keys_.close();
        gt3r::stop_text_input(chat_window_);
        chat_window_ = nullptr;
    }
    void send_chat_text(const std::string& text) {
        if (net::lobby().send_chat(text)) chat_scroll_ = 0;
        else if (net::clean_chat_text(text).empty()) return;
        else if (!net::lobby().chat_ready()) status("Chat: not connected to a lobby yet", true);
        else status("Chat: too fast, wait a moment", true); // six messages in five seconds
    }

    // True when the chat takes this frame's pad and pointer (see update()).
    bool chat_frame(App& app) {
        net::Lobby& l = net::lobby();
        const u64 version = l.chat_version();
        if (version != chat_seen_version_) {
            const bool fresh = version > chat_seen_version_ && !l.chat_history().empty() && !l.chat_history().back().mine;
            chat_seen_version_ = version;
            if (fresh && !chat_open_) {
                ++chat_unread_;
                if (page() == kPageLobby) chat_preview_until_ = SDL_GetTicks() + 6000;
            }
        }
        if (page() != kPageLobby) {
            close_chat();
            return false;
        }
        if (chat_unread_ > 0 && !chat_open_ && chat_preview_until_ == 0) chat_preview_until_ = SDL_GetTicks() + 6000;
        MenuInput& m = app.menu();
        // The on-screen keyboard owns the pointer while it is open. This must run before the
        // chat click handling below: most keys sit outside the chat panel, so a tap on a
        // letter used to fall through to "click outside closes chat" and only a pad
        // (Square to open, Cross to type) could use chat on Android.
        if (chat_open_ && chat_keys_.is_open()) {
            const gt3r::TextKeyboard::Result r = chat_keys_.update(m, app_.pointer(), chat_input_);
            if (r == gt3r::TextKeyboard::Result::Done) {
                send_chat_text(chat_input_);
                chat_input_.clear();
                // A pad stays in the keyboard for the next message; a finger returns to the
                // chat box, where the quick messages, Send and the X are one tap away.
                if (!app_.touch_ui()) chat_keys_.open("Chat", "Send", false);
            } else if (r == gt3r::TextKeyboard::Result::Cancel) {
                m.suppress(); // back to the chat box (quick messages, the input line)
            }
            return true;
        }
        // Pointer clicks/taps that arrive as actions (mouse, finger, the VR ray, scripted runs).
        for (const gt3r::PointerInput::Action& a : app_.pointer()) {
            if (a.kind == gt3r::PointerInput::Action::Kind::Drag && chat_open_) {
                // Dragging the history scrolls it (content follows the finger).
                if (chat_history_rect().contains(a.sx, a.sy)) {
                    if (chat_drag_y_ >= 0) {
                        chat_drag_acc_ += a.y - chat_drag_y_;
                        const int lines = int(chat_drag_acc_ / 11);
                        if (lines) {
                            const int most = std::max(0, int(l.chat_history().size()) - kChatVisible);
                            chat_scroll_ = std::clamp(chat_scroll_ + lines, 0, most);
                            chat_drag_acc_ -= float(lines * 11);
                        }
                    }
                    chat_drag_y_ = a.y;
                }
                continue;
            }
            if (a.kind == gt3r::PointerInput::Action::Kind::DragEnd) { chat_drag_y_ = -1, chat_drag_acc_ = 0; continue; }
            if (a.kind != gt3r::PointerInput::Action::Kind::Click) continue;
            if (chat_swallow_click_ && SDL_GetTicks() < chat_swallow_until_) { chat_swallow_click_ = false; continue; }
            if (!chat_open_) {
                if (inflated(kChatChip, 6).contains(a.x, a.y)) chat_open_request_ = true;
                continue;
            }
            bool acted = false;
            for (int i = 0; i < kQuickCount && !acted; ++i)
                if (inflated(quick_rect(i), 3).contains(a.x, a.y)) chat_quick_ = i, send_chat_text(kQuickMessages[i]), acted = true;
            if (!acted && inflated(chat_scroll_up_rect(), 3).contains(a.x, a.y))
                chat_scroll_ = std::min(chat_scroll_ + kChatVisible, std::max(0, int(l.chat_history().size()) - kChatVisible)), acted = true;
            if (!acted && inflated(chat_scroll_down_rect(), 3).contains(a.x, a.y))
                chat_scroll_ = std::max(0, chat_scroll_ - kChatVisible), acted = true;
            if (!acted && inflated(chat_send_rect(), 3).contains(a.x, a.y)) send_chat_text(chat_input_), chat_input_.clear(), acted = true;
            if (!acted && inflated(chat_input_rect(), 3).contains(a.x, a.y) && game_keyboard()) chat_keys_.open("Chat", "Send", false), acted = true;
            if (!acted && (inflated(chat_close_rect(), 5).contains(a.x, a.y) || !kChatPanel.contains(a.x, a.y))) close_chat(), acted = true;
        }
        if (!chat_open_) {
            if (chat_open_request_ || m.pressed(PadButton::Select)) {
                open_chat();
                m.suppress();
                return true;
            }
            return false;
        }
        if (m.pressed(PadButton::Triangle)) {
            close_chat();
            m.suppress();
            return true;
        }
        if (m.pressed(PadButton::L1)) chat_quick_ = (chat_quick_ + kQuickCount - 1) % kQuickCount, chat_focus_ = chat_quick_;
        if (m.pressed(PadButton::R1)) chat_quick_ = (chat_quick_ + 1) % kQuickCount, chat_focus_ = chat_quick_;
        if (m.pressed(PadButton::L2)) chat_scroll_ = std::min(chat_scroll_ + kChatVisible, std::max(0, int(l.chat_history().size()) - kChatVisible));
        if (m.pressed(PadButton::R2)) chat_scroll_ = std::max(0, chat_scroll_ - kChatVisible);
        // Cross sends the chosen quick message on a pad; on a keyboard Cross is a letter key,
        // and the chips are a click there.
        if (!Ui::prompts_keyboard()) {
            // The pad moves a focus over the chat's controls: the quick messages in a row, the
            // input line and Send below them, the close X above; Cross acts on the focused one.
            if (const int h = m.horizontal()) {
                if (chat_focus_ < kQuickCount) chat_focus_ = std::clamp(chat_focus_ + h, 0, kQuickCount - 1), chat_quick_ = chat_focus_;
                else if (chat_focus_ != kFocusClose) chat_focus_ = h > 0 ? kFocusSend : kFocusInput;
            }
            if (const int v = m.vertical()) {
                if (chat_focus_ == kFocusClose) chat_focus_ = v > 0 ? chat_quick_ : kFocusClose;
                else if (chat_focus_ < kQuickCount) chat_focus_ = v > 0 ? kFocusInput : kFocusClose;
                else if (v < 0) chat_focus_ = chat_quick_;
            }
            if (m.pressed(PadButton::Cross)) {
                if (chat_focus_ < kQuickCount) send_chat_text(kQuickMessages[chat_focus_]);
                else if (chat_focus_ == kFocusClose) close_chat();
                else if (chat_focus_ == kFocusSend && !chat_input_.empty()) send_chat_text(chat_input_), chat_input_.clear();
                else chat_keys_.open("Chat", "Send", false); // the input line, or Send with nothing typed
                m.suppress();
                return true;
            }
        }
        if (m.pressed(PadButton::Square) && !Ui::prompts_keyboard()) chat_keys_.open("Chat", "Send", false);
        return true;
    }

    // True when the chat took the event (see on_event()).
    bool chat_event(const SDL_Event& e) {
        if (page() != kPageLobby || keyboard_open()) return false;
        if (!chat_open_) {
            if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_T && !e.key.repeat) {
                chat_open_request_ = true;
                return true;
            }
            float x = 0, y = 0;
            if (gt3r::pointer_down(e, x, y) && inflated(kChatChip, 6).contains(x, y)) {
                chat_open_request_ = true;
                chat_swallow_click_ = true; // the tap's Click action lands inside the panel
                chat_swallow_until_ = SDL_GetTicks() + 600;
                return true;
            }
            return false;
        }
        if (chat_keys_.is_open()) {
            if (e.type == SDL_EVENT_TEXT_INPUT) chat_keys_.close(); // a real keyboard types instead
            else {
                pointer_.event(e); // the on-screen keyboard's taps (taken in chat_frame)
                return true;
            }
        }
        float x = 0, y = 0;
        if (gt3r::pointer_down(e, x, y)) return true; // chat_frame acts on the app's pointer actions
        if (e.type == SDL_EVENT_MOUSE_WHEEL) {
            const int most = std::max(0, int(net::lobby().chat_history().size()) - kChatVisible);
            chat_scroll_ = std::clamp(chat_scroll_ + (e.wheel.y > 0 ? 3 : -3), 0, most);
            return true;
        }
        if (e.type == SDL_EVENT_KEY_DOWN && (e.key.key == SDLK_PAGEUP || e.key.key == SDLK_PAGEDOWN)) {
            const int most = std::max(0, int(net::lobby().chat_history().size()) - kChatVisible);
            chat_scroll_ = std::clamp(chat_scroll_ + (e.key.key == SDLK_PAGEUP ? kChatVisible : -kChatVisible), 0, most);
            return true;
        }
        const gt3r::TextKeyboard::Result r = gt3r::text_field_event(e, chat_input_, false);
        if (r == gt3r::TextKeyboard::Result::Done) {
            send_chat_text(chat_input_);
            chat_input_.clear();
        } else if (r == gt3r::TextKeyboard::Result::Cancel) close_chat();
        return true;
    }

    void draw_chat(Ui& ui) {
        net::Lobby& l = net::lobby();
        if (!chat_open_) {
            // The chip, and a preview of the newest messages while they are fresh.
            const bool hot = gt3r::hovering(pointer_, kChatChip);
            ui.fill_round(kChatChip.x, kChatChip.y, kChatChip.w, kChatChip.h, 4, hot ? kBlue.fill : colors::kPanel);
            ui.frame_round(kChatChip.x, kChatChip.y, kChatChip.w, kChatChip.h, 4, 1, chat_unread_ ? colors::kAccent : kBlue.edge);
            ui.touch_first(inflated(kChatChip, 8)); // beats the on-screen D-pad under it
            std::string label = app_.touch_ui() ? "Chat" : "Chat {Select}"; // (T opens it on a keyboard too)
            if (chat_unread_) label += " (" + std::to_string(chat_unread_) + ")";
            ui.text_center_in(kChatChip.x, kChatChip.w, kChatChip.y + 5, label, chat_unread_ ? colors::kAccent : colors::kText);
            const auto& history = l.chat_history();
            if (!history.empty() && SDL_GetTicks() < chat_preview_until_) {
                const int shown = std::min(3, int(history.size()));
                const float h = 8 + float(shown) * 12;
                const gt3r::UiRect box{kChatChip.x + kChatChip.w / 2 - 160, kChatChip.bottom() + 4, 320, h};
                ui.fill_round(box.x, box.y, box.w, box.h, 4, Color{17, 27, 43, 225});
                ui.frame_round(box.x, box.y, box.w, box.h, 4, 1, kBlue.edge);
                float y = box.y + 5;
                for (int i = int(history.size()) - shown; i < int(history.size()); ++i) {
                    const net::ChatMessage& msg = history[size_t(i)];
                    const std::string name = Ui::clip(msg.sender, 70) + ": ";
                    ui.text(box.x + 8, y, name, colors::kAccent);
                    ui.text(box.x + 8 + Ui::text_width(name), y, Ui::clip(msg.text, box.w - 24 - Ui::text_width(name)), colors::kText);
                    y += 12;
                }
            }
            return;
        }
        const gt3r::UiRect& p = kChatPanel;
        ui.fill_round(p.x, p.y, p.w, p.h, 6, Color{17, 27, 43, 242});
        ui.fill_round(p.x + 1, p.y + 1, p.w - 2, 16, 5, kBlue.fill);
        ui.frame_round(p.x, p.y, p.w, p.h, 6, 1, kBlue.edge);
        ui.text(p.x + 8, p.y + 4, "CHAT", colors::kText);
        ui.text(p.x + 44, p.y + 4, app_.touch_ui() ? "Tap a quick message, or tap the box to type"
                                                  : Ui::prompts_keyboard() ? "Esc: close   Enter: send" : "{Triangle}: close", colors::kDim);
        const gt3r::UiRect close = chat_close_rect();
        ui.fill_round(close.x, close.y, close.w, close.h, 3, kRed.fill);
        ui.text_center_in(close.x, close.w, close.y + 4, "X", colors::kText);
        ui.touch_first(p);
        const auto& history = l.chat_history();
        const int end = std::max(0, int(history.size()) - chat_scroll_);
        const int first = std::max(0, end - kChatVisible);
        float y = p.y + 22;
        if (history.empty()) ui.text(p.x + 8, y, "No messages yet - say hello!", colors::kDim);
        for (int i = first; i < end; ++i) {
            const net::ChatMessage& msg = history[size_t(i)];
            const std::string name = Ui::clip(msg.sender, 90) + ": ";
            ui.text(p.x + 8, y, name, msg.mine ? colors::kGood : colors::kAccent);
            ui.text(p.x + 8 + Ui::text_width(name), y, Ui::clip(msg.text, p.w - 24 - Ui::text_width(name)), colors::kText);
            y += 11;
        }
        if (chat_scroll_ > 0) ui.text_right(p.right() - 36, p.y + 22, "older messages", colors::kDim);
        for (int i = 0; i < 2; ++i) {
            const gt3r::UiRect r = i ? chat_scroll_down_rect() : chat_scroll_up_rect();
            const bool hot = gt3r::hovering(pointer_, r);
            ui.fill_round(r.x, r.y, r.w, r.h, 4, hot ? kBlue.fill : colors::kPanel);
            ui.frame_round(r.x, r.y, r.w, r.h, 4, 1, kBlue.edge);
            ui.text_center_in(r.x, r.w, r.y + 4, i ? "v" : "^", colors::kText);
        }
        for (int i = 0; i < kQuickCount; ++i) {
            const gt3r::UiRect r = quick_rect(i);
            const bool chosen = i == chat_quick_, hot = gt3r::hovering(pointer_, r);
            ui.fill_round(r.x, r.y, r.w, r.h, 4, chosen || hot ? kBlue.fill : colors::kPanel);
            ui.frame_round(r.x, r.y, r.w, r.h, 4, 1, chosen ? colors::kAccent : kBlue.edge);
            ui.text_center_in(r.x, r.w, r.y + 6, kQuickMessages[i], chosen ? colors::kAccent : colors::kText);
        }
        ui.text_right(p.right() - 8, p.bottom() - 42, app_.touch_ui() ? "Drag messages to scroll"
                                                      : Ui::prompts_keyboard() ? "Quick messages: click"
                                                                               : "{Arrows}: move  {Cross}: select  {Square}: type  {L2}/{R2}: scroll",
                      colors::kDim);
        const gt3r::UiRect input = chat_input_rect(), send = chat_send_rect();
        ui.fill_round(input.x, input.y, input.w, input.h, 4, colors::kBackground);
        ui.frame_round(input.x, input.y, input.w, input.h, 4, 1, colors::kAccent);
        const std::string shown = chat_input_.empty() ? (app_.touch_ui() ? "Tap here to type..." : "Type a message...") : chat_input_ + "_";
        ui.text(input.x + 6, input.y + 5, Ui::clip(shown, input.w - 12), chat_input_.empty() ? colors::kDim : colors::kText);
        ui.fill_round(send.x, send.y, send.w, send.h, 4, kGreen.fill);
        ui.frame_round(send.x, send.y, send.w, send.h, 4, 1, kGreen.edge);
        ui.text_center_in(send.x, send.w, send.y + 5, "Send", colors::kText);
        if (!Ui::prompts_keyboard() && !app_.touch_ui()) {
            const gt3r::UiRect f = inflated(chat_focus_rect(chat_focus_), 2);
            ui.frame_round(f.x, f.y, f.w, f.h, 5, 2, colors::kAccent);
        }
    }

    // ---- Our pages: the courses, the car rules.

    void side_page_update(MenuInput& m) override {
        if (page() == Page::Courses) update_courses(m);
        else if (page() == Page::Tires) update_tires(m);
        else if (page() == Page::InternetLobbies) update_internet_lobbies(m);
        else if (page() == Page::CpuCars) update_cpu_cars(m);
        else if (page() == Page::ViewCars) update_view_cars(m);
        else if (page() == Page::ViewTrack) update_view_track(m);
        else update_rules(m);
    }
    void side_page_render(Ui& ui) override {
        if (page() == Page::Courses) render_courses(ui);
        else if (page() == Page::Tires) render_tires(ui);
        else if (page() == Page::InternetLobbies) render_internet_lobbies(ui);
        else if (page() == Page::CpuCars) render_cpu_cars(ui);
        else if (page() == Page::ViewCars) render_view_cars(ui);
        else if (page() == Page::ViewTrack) render_view_track(ui);
        else render_rules(ui);
    }

    std::vector<net::DirectoryLobby> internet_lobbies() const {
        std::vector<net::DirectoryLobby> out;
        const std::string disc = app_.disc() ? net::online_disc(app_.disc()->info()).value_or(rv::OnlineDisc{}).id : std::string();
        for (const net::DirectoryLobby& lobby : net::relay_directory().found())
            if (lobby.disc == disc) out.push_back(lobby);
        return out;
    }

    void more_internet() { // the list's next page
        internet_offset_ = u16(internet_offset_ + net::RelayDirectory::kPageSize), internet_sel_ = 0;
        internet_note_.clear();
        const std::string disc = app_.disc() ? net::online_disc(app_.disc()->info()).value_or(rv::OnlineDisc{}).id : std::string();
        net::relay_directory().browse(online_server(app_.config()), disc, internet_offset_);
    }
    // Into a listed lobby: through its own relay server, as a join link (open_launch_session, on the start page).
    void join_listed(const net::DirectoryLobby& lobby) {
        if (lobby.watchable) { // (its race is on: nobody can join it now)
            const auto go = [this, lobby] { start_watching(lobby.relay, lobby.code, lobby.name); };
            if (!face_) return go();
            face_ask_ = Question{"Spectate", "Watch this race?", lobby.name, lobby.track_name, "Watch", "Cancel", go};
            return;
        }
        gt3r::LaunchSession session;
        session.kind = gt3r::LaunchSession::Kind::Join;
        session.code = lobby.code;
        session.server = lobby.relay;
        listed_join_ = lobby;
        internet_note_.clear();
        gt3r::request_launch_session(std::move(session));
        open_page(kPageStart);
    }

    // ---- Watching a lobby's race (net/spectate.h): its session is not joined.

    void start_watching(const std::string& relay, const std::string& code, const std::string& name) {
        stop_watching();
        const std::string server = relay.empty() ? online_server(app_.config()) : relay;
        internet_note_.clear();
        if (page() != Page::InternetLobbies) open_page(Page::InternetLobbies);
        auto w = std::make_shared<net::Spectator>();
        std::string error;
        if (server.empty()) error = "Choose a relay server first.";
        else if (w->open(server, code, &error)) {
            watch_ = std::move(w), watch_name_ = name;
            return;
        }
        watch_failed(error);
    }
    void stop_watching() {
        if (watch_) watch_->close();
        watch_.reset();
        watch_packages_.clear(), watch_asked_.clear();
        watch_name_.clear(), watch_note_.clear(), watched_round_ = 0;
    }
    void watch_failed(std::string why) { // (a copy: it may be the client's own text)
        stop_watching();
        internet_note_ = why;
        status(why, true);
        refresh_directory();
    }
    std::string watch_text() const {
        using S = net::Spectator::State;
        if (!watch_note_.empty()) return watch_note_;
        switch (watch_->state()) {
        case S::Asking: return "Asking the relay server...";
        case S::Waiting: return "Waiting for the race to start.";
        default: return "Getting the race...";
        }
    }
    // Each frame while a race is watched for. True: the race began.
    bool watch_frame() {
        if (const std::optional<net::WatchRequest> asked = net::take_watch_request()) {
            if (net::lobby().session().active()) status("Leave this lobby to watch another race.", true);
            else if (asked->link && other_server(asked->server) && face_) {
                open_page(Page::InternetLobbies);
                face_ask_ = Question{"Spectate", "Watch the race of " + rv::format_code(asked->code) + "?", "Another relay server, not yours: " + asked->server, "", "Watch", "Cancel",
                                     [this, r = *asked] { start_watching(r.server, r.code, ""); }};
            } else start_watching(asked->server, asked->code, "");
        }
        if (!watch_) return false;
        if (page() != Page::InternetLobbies) return stop_watching(), false; // (gone elsewhere)
        watch_->poll();
        if (watch_->state() == net::Spectator::State::Failed) return watch_failed(watch_->error()), false;
        if (watch_->state() != net::Spectator::State::Ready) return watch_note_.clear(), false;
        const net::WatchCard card = *watch_->card(); // (a copy: a car installed below sets the disc's side up anew)
        if (watch_name_.empty()) watch_name_ = card.lobby;
        net::Lobby& l = net::lobby();
        if (!card.disc.empty() && card.disc != l.disc_id) return watch_failed("That race is on another disc of the game."), false;
        gt3r::Vfs* vfs = app_.vfs();
        const std::string forward = card.course.rfind("r_", 0) == 0 ? card.course.substr(2) : card.course.front() == '_' ? card.course.substr(1) : card.course;
        if (!vfs || (!vfs->exists("crs/" + card.course) && !vfs->exists("crs/" + forward))) return watch_failed("This disc does not have the race's course."), false;
        if (!watch_cars_here(card)) return false;
        if (watched_round_ == card.round) return false; // (left already, or just seen)
        watched_round_ = card.round;
        watch_note_.clear();
        net::OnlineRace online = net::race_of(with_stand_ins(card), l.build_car);
        online.watch = watch_;
        race(std::move(online));
        return in_race_;
    }
    // The mod cars this disc lacks, from the mod server (as a lobby's: net::Lobby::fetch_packages); false while they come.
    bool watch_cars_here(const net::WatchCard& card) {
        net::Lobby& l = net::lobby();
        for (const net::WatchCard::Car& c : card.cars) {
            const std::string& hash = c.choice.package;
            if (hash.empty() || l.server.empty() || !l.wants_package || !l.wants_package(c.choice) || !watch_asked_.insert(hash).second) continue;
            watch_packages_[hash] = std::make_unique<net::ServerPackage>(l.server, hash, c.choice.package_size);
        }
        for (auto it = watch_packages_.begin(); it != watch_packages_.end();) {
            if (it->second->state() == net::ServerPackage::State::Coming) {
                watch_note_ = "Getting a mod car (" + std::to_string(it->second->received() / 1024) + " KB)...";
                return false;
            }
            const std::string hash = it->first;
            const std::unique_ptr<net::ServerPackage> p = std::move(it->second);
            it = watch_packages_.erase(it);
            for (const net::WatchCard::Car& c : card.cars)
                if (c.choice.package == hash) {
                    std::string why = p->state() == net::ServerPackage::State::Done && l.on_package ? l.on_package(hash, p->take(), c.choice, c.player) : p->error();
                    if (!why.empty()) LOG_WARN("Watch: %s's car %s: %s", c.player.c_str(), c.choice.label.c_str(), why.c_str());
                    break;
                }
        }
        return true;
    }
    // A car this disc cannot build is shown as its donor, or as any other car: the race itself is not touched by it.
    net::WatchCard with_stand_ins(net::WatchCard card) {
        net::Lobby& l = net::lobby();
        const auto usable = [&](net::CarChoice& c) {
            if (!l.digest_car || !l.check_car) return false;
            net::CarChoice t = c;
            t.digest = l.digest_car(t); // (shown only: its owner's numbers need not be ours)
            if (!t.digest || !l.check_car(t, net::LobbyLimits{}).empty()) return false;
            c = t;
            return true;
        };
        for (net::WatchCard::Car& car : card.cars) {
            if (usable(car.choice)) continue;
            LOG_WARN("Watch: this disc has no %s (%s's car): another is shown", car.choice.label.c_str(), car.player.c_str());
            net::CarChoice other;
            other.label = car.choice.donor, other.automatic = car.choice.automatic;
            if (!other.label.empty() && usable(other)) {
                car.choice = other;
                continue;
            }
            other.label = cars_ && !cars_->cars().empty() ? cars_->cars().front().label : std::string();
            usable(other);
            car.choice = other;
        }
        return card;
    }

    // The relay has no lobby with the code: one picked from the list closed since it was listed, so back to the list, without it
    // and asked for anew. (The engine's own words, "The host refused: no session with that code", say neither.)
    void on_session_event(const rv::Event& e) override {
        using K = rv::Event::Kind;
        if (e.kind != K::Rejected && e.kind != K::Disconnected && e.kind != K::Joined) return;
        const std::optional<net::DirectoryLobby> listed = std::exchange(listed_join_, std::nullopt);
        if (e.kind != K::Rejected || e.text != "no session with that code") return;
        if (!listed) return status("No open lobby has that code: it may have closed", true);
        LOG_INFO("Online: the listed lobby %s on %s has closed", listed->code.c_str(), listed->relay.c_str());
        status("", false);
        internet_offset_ = 0, internet_sel_ = 0;
        refresh_directory();
        net::relay_directory().forget(listed->relay, listed->code);
        internet_note_ = (listed->name.empty() ? std::string("That lobby") : listed->name) + " has just closed. Choose another.";
        open_page(Page::InternetLobbies);
    }

    void update_internet_lobbies(MenuInput& m) {
        const std::vector<net::DirectoryLobby> lobbies = internet_lobbies();
        const bool more = internet_offset_ + net::RelayDirectory::kPageSize < net::relay_directory().total();
        const int refresh_row = int(lobbies.size());
        const int more_row = refresh_row + 1;
        const int back_row = more_row + int(more);
        const int rows = back_row + 1;
        internet_sel_ = std::clamp(internet_sel_, 0, rows - 1);
        bool back = false;
        if (watch_) { // (the note says what it waits for)
            if (!face_) internet_note_ = "Spectate " + (watch_name_.empty() ? rv::format_code(watch_->code()) : watch_name_) + ": " + watch_text() + "  Back: cancel";
            pointer_.clear();
            if (m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle)) stop_watching(), internet_note_.clear();
            return;
        }
        row_pointer(internet_sel_, [&](int row, int, bool cross) {
            if (row < 0 || row == back_row) {
                open_page(kPageStart);
                return false;
            }
            if (!cross) return true;
            if (row >= 0 && row < int(lobbies.size())) {
                join_listed(lobbies[size_t(row)]);
                return false;
            }
            if (row == refresh_row) {
                internet_offset_ = 0;
                internet_sel_ = 0;
                refresh_directory();
            } else if (more && row == more_row) {
                more_internet();
            }
            return true;
        }, rows, &back);
        if (page() != Page::InternetLobbies) return;
        internet_sel_ = (internet_sel_ + m.vertical() + rows) % rows;
        if (back || m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle)) return open_page(kPageStart);
        if (m.pressed(PadButton::Cross)) {
            if (internet_sel_ < int(lobbies.size())) {
                join_listed(lobbies[size_t(internet_sel_)]);
            } else if (internet_sel_ == refresh_row) {
                internet_offset_ = 0;
                internet_sel_ = 0;
                refresh_directory();
            } else if (more && internet_sel_ == more_row) {
                more_internet();
            } else {
                open_page(kPageStart);
            }
        }
    }

    // The relay whose lobbies the list shows: the one chosen now (browse asks for its lobbies), or every relay with none.
    std::string browsed_relay() const {
        const std::string server = online_server(app_.config());
        return server.empty() ? "every relay" : server;
    }

    void render_internet_lobbies(Ui& ui) {
        const std::vector<net::DirectoryLobby> lobbies = internet_lobbies();
        const bool more = internet_offset_ + net::RelayDirectory::kPageSize < net::relay_directory().total();
        const std::string hint = net::relay_directory().error().empty()
                                     ? std::to_string(net::relay_directory().total()) + " public lobbies on " + browsed_relay()
                                     : Ui::clip(net::relay_directory().error(), 220);
        ui.fill(0, 20, Ui::kWidth, Ui::kHeight - 36, colors::kBackground);
        themed_header(ui, "INTERNET LOBBIES", hint, kBlue);
        for (size_t i = 0; i < lobbies.size(); ++i) {
            const net::DirectoryLobby& lobby = lobbies[i];
            const std::string players = std::to_string(lobby.players.size()) + "/" + std::to_string(lobby.player_limit) +
                                        (lobby.watchable ? " racing, can be watched" : lobby.racing ? " racing" : " waiting");
            const std::string detail = lobby.track_name.empty() ? players : lobby.track_name + " · " + players;
            draw_row(ui, int(i), kListY + float(i) * kListH, int(i) == internet_sel_,
                     (lobby.watchable ? "Watch " : "Join ") + (lobby.name.empty() ? std::string("public lobby") : lobby.name), detail, true, false, 400, 620, 0, {},
                     colors::kDim, 20, {&kBlue});
        }
        const int refresh = int(lobbies.size());
        draw_row(ui, refresh, kListY + float(refresh) * kListH, refresh == internet_sel_, "Refresh lobby list",
                 "Scan " + browsed_relay(), true, false, 400, 620, 0, {}, colors::kDim, 20, {&kBlue});
        int next = refresh + 1;
        if (more) {
            draw_row(ui, next, kListY + float(next) * kListH, next == internet_sel_, "More lobbies",
                     "Next page", true, false, 400, 620, 0, {}, colors::kDim, 20, {&kBlue});
            ++next;
        }
        draw_row(ui, next, kListY + float(next) * kListH + 4, next == internet_sel_, "Back to Online Battle", "", true,
                 false, 400, 620, 0, {}, colors::kDim, 20, {&kBlue});
        if (lobbies.empty()) {
            const std::string message = net::relay_directory().error().empty() ? "No public lobbies found yet. Refresh to scan again."
                                                                                : "Could not reach the public lobby directory.";
            ui.text(24, 84, message, colors::kDim);
        }
        if (!internet_note_.empty()) ui.text(24, kListY + float(next + 1) * kListH + 26, Ui::clip(internet_note_, 590), colors::kBad);
        gt3r::footer_actions(ui, "{Up/Down}: choose   {Cross}: join or refresh", {{"{Triangle}: back", 0}}, hits_, kHitFooter,
                             pointer_);
    }

    void update_cpu_cars(MenuInput& m) {
        net::Lobby& l = net::lobby();
        const int count = l.host() ? cpu_count_ : int(l.session().settings().cpu.size());
        const int back_row = count;
        const int rows = count + 1;
        cpu_sel_ = std::clamp(cpu_sel_, 0, rows - 1);
        float scroll = float(cpu_top_) * kListH;
        const float before = scroll;
        bool back = false;
        row_pointer(cpu_sel_, [&](int row, int, bool cross) {
            if (row < 0 || row == back_row) { back_to_lobby(kCpuCars); return false; }
            if (cross && l.host()) open_cpu_car_picker(row);
            return page() == Page::CpuCars;
        }, rows, &back, &scroll, nullptr, 3 * kListH);
        if (page() != Page::CpuCars) return;
        if (scroll != before) cpu_top_ = std::clamp(int(scroll / kListH + 0.5f), 0, std::max(0, rows - kCourseRows));
        int step = m.vertical();
        if (m.pressed(PadButton::L1)) step = -10;
        if (m.pressed(PadButton::R1)) step = 10;
        if (step) cpu_sel_ = std::clamp(cpu_sel_ + step, 0, rows - 1);
        if (cpu_sel_ < cpu_top_) cpu_top_ = cpu_sel_;
        if (cpu_sel_ >= cpu_top_ + kCourseRows) cpu_top_ = cpu_sel_ - kCourseRows + 1;
        if (back || m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle)) return back_to_lobby(kCpuCars);
        if (m.pressed(PadButton::Cross)) {
            if (cpu_sel_ == back_row) return back_to_lobby(kCpuCars);
            if (l.host()) open_cpu_car_picker(cpu_sel_);
        }
    }

    void render_cpu_cars(Ui& ui) {
        net::Lobby& l = net::lobby();
        const bool host = l.host();
        const int count = host ? cpu_count_ : int(l.session().settings().cpu.size());
        ui.fill(0, 20, Ui::kWidth, Ui::kHeight - 36, colors::kBackground);
        themed_header(ui, "CPU CARS", std::to_string(count) + " CPU cars", kBlue);
        for (int i = cpu_top_; i < count && i < cpu_top_ + kCourseRows; ++i) {
            std::string car;
            if (host && size_t(i) < cpu_choices_.size()) car = cars_ ? cars_->name(cpu_choices_[size_t(i)].label) : cpu_choices_[size_t(i)].label;
            else if (const Bytes* data = l.session().car_info(u8(gt3r::net::kCpuId + i)))
                if (const std::optional<net::Member> member = net::decode_member(*data); member && member->choice)
                    car = cars_ ? cars_->name(member->choice->label) : member->choice->label;
            draw_row(ui, i, kListY + float(i - cpu_top_) * kListH, i == cpu_sel_, "CPU car " + std::to_string(i + 1),
                     car.empty() ? "Loading..." : car, host, false, 400, 620, 0, host ? "{Cross}: choose a car" : "", colors::kDim, 20, {&kBlue});
        }
        if (count > kCourseRows)
            ui.text_right(Ui::kWidth - 24, kListY + float(kCourseRows) * kListH + 8,
                          std::to_string(cpu_top_ + 1) + "-" + std::to_string(std::min(count, cpu_top_ + kCourseRows)) + " of " + std::to_string(count), colors::kDim);
        const int back_y = std::min(kCourseRows, count - cpu_top_);
        if (count - cpu_top_ < kCourseRows)
            draw_row(ui, count, kListY + float(back_y) * kListH + 4, count == cpu_sel_, "Back to lobby", "", true, false,
                 400, 620, 0, {}, colors::kDim, 20, {&kBlue});
        gt3r::footer_actions(ui, host ? "{Up/Down}: choose   {Cross}: change CPU car" : "{Up/Down}: view the lineup",
                             {{"{Triangle}: back to lobby", 0}}, hits_, kHitFooter, pointer_);
    }

    void open_cpu_car_picker(int i) {
        if (!cars_ || i < 0 || i >= cpu_count_ || size_t(i) >= cpu_choices_.size()) return;
        CarPickerOptions options;
        options.title = "ONLINE BATTLE: CPU CAR " + std::to_string(i + 1);
        options.favorites = rt_.game().favorite_cars;
        options.now = {cpu_choices_[size_t(i)].label, cpu_choices_[size_t(i)].paint};
        options.allowed = [](const CarCatalog::Car& c) { return net::lobby().patch_problem(c.label).empty(); };
        options.keep_open = [](App&) {
            net::Lobby& l = net::lobby();
            l.poll();
            return !l.closed() && l.active() && l.session().in_lobby();
        };
        show_picker(std::move(options), [this, i](const PickedCar& picked) {
            net::CarChoice& choice = cpu_choices_[size_t(i)];
            choice = net::CarChoice{};
            choice.label = picked.label;
            choice.paint = u8(std::clamp(picked.paint, 0, 127));
            if (net::lobby().digest_car) choice.digest = net::lobby().digest_car(choice);
            settings_changed();
            remember();
        });
    }
    // The car picker: the menu pages' while they are up, else the app's own page.
    void show_picker(CarPickerOptions options, std::function<void(const PickedCar&)> chosen) {
        if (face_) picker_ = std::make_unique<LobbyCarPicker>(app_, cars_, std::move(options), std::move(chosen)), picker_page_ = page();
        else app_.push(make_car_picker(app_, cars_, std::move(options), std::move(chosen)));
    }

    int cpu_limit() const {
        const net::Lobby& l = net::lobby();
        if (!l.host()) return int(l.session().settings().cpu.size());
        return std::clamp(gt3r::net::kMaxRaceCars - player_limit_, 0, gt3r::net::kMaxCpuCars);
    }

    static constexpr int kCourseRows = 16;
    static constexpr float kListY = 46, kListH = 15;

    // Course select, as the game's own course pages show it: the highlighted course's photo big,
    // its map outline over the photo's top-left corner, its logo top-right, name and length under
    // it, and a strip of course thumbnails along the bottom. Left/Right moves along the strip,
    // L1/R1 jumps by ten, Down cycles the filter, Up cycles the sort, Square clears both, Cross
    // races here, Triangle goes back. The strip shows course_view_ (indices into courses_, the
    // filter applied and the sort ordered); course_pick_/course_top_ are positions in that view
    // while course_sel_ stays an index into courses_, so course ids and the protocol never change.
    static constexpr int kCourseStrip = 9; // thumbnails shown at once
    // The filters Down cycles and the sorts Up cycles (course_filter_/course_sort_ index these).
    static constexpr const char* kCourseFilters[] = {"All", "Short", "Medium", "Long", "With photo", "No photo"};
    static constexpr const char* kCourseSorts[] = {"Default", "Name A-Z", "Length short-long", "Length long-short"};
    static constexpr int kCourseFilterCount = 6, kCourseSortCount = 4;
    // The chips' pointer args, registered as kHitFooter like the footer's back button (arg 0):
    // row_pointer hands a footer click to the action as row -1 - arg and ignores footer hovers,
    // so the chips ride that mechanism without touching the row handling.
    enum CourseChip { kChipFilter = 1, kChipSort, kChipClear };

    bool course_passes(int i, float length_m) {
        switch (course_filter_) {
        case 1: return length_m > 0 && length_m < 2500;                     // Short (< 2.5 km)
        case 2: return length_m >= 2500 && length_m <= 4500;                // Medium (2.5-4.5 km)
        case 3: return length_m > 4500;                                     // Long (> 4.5 km)
        case 4: return track_.has_photo_file(app_, courses_[size_t(i)].label);
        case 5: return !track_.has_photo_file(app_, courses_[size_t(i)].label);
        default: return true; // All (a course of unknown length shows here, and under the photo filters)
        }
    }
    // Rebuilds course_view_ from the filter and sort. The highlighted course stays highlighted
    // when it is still in view (keep: its index into courses_, or -1); otherwise the pick falls
    // back to `fallback`, clamped into the view.
    void rebuild_course_view(int keep, int fallback) {
        const bool need_length = (course_filter_ >= 1 && course_filter_ <= 3) || course_sort_ >= 2;
        std::vector<float> lengths;
        if (need_length) {
            lengths.reserve(courses_.size());
            for (const gt3r::LobbyCourse& c : courses_) lengths.push_back(track_.length_m(app_, c.label));
        }
        course_view_.clear();
        for (int i = 0; i < int(courses_.size()); ++i)
            if (course_passes(i, need_length ? lengths[size_t(i)] : 0)) course_view_.push_back(i);
        if (course_sort_ == 1) {
            auto lower = [](const std::string& s) {
                std::string out = s;
                for (char& ch : out)
                    if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
                return out;
            };
            std::stable_sort(course_view_.begin(), course_view_.end(), [&](int a, int b) {
                return lower(courses_[size_t(a)].name) < lower(courses_[size_t(b)].name);
            });
        } else if (course_sort_ >= 2) {
            const bool ascending = course_sort_ == 2;
            std::stable_sort(course_view_.begin(), course_view_.end(), [&](int a, int b) {
                const float la = lengths[size_t(a)], lb = lengths[size_t(b)];
                if ((la > 0) != (lb > 0)) return la > 0; // unknown length last, either way round
                return ascending ? la < lb : la > lb;
            });
        }
        const auto at = std::find(course_view_.begin(), course_view_.end(), keep);
        course_pick_ = at != course_view_.end() ? int(at - course_view_.begin())
                                                : std::clamp(fallback, 0, std::max(0, int(course_view_.size()) - 1));
        course_top_ = std::clamp(course_top_, 0, std::max(0, int(course_view_.size()) - kCourseStrip));
    }
    int highlighted_course() const {
        return course_pick_ >= 0 && course_pick_ < int(course_view_.size()) ? course_view_[size_t(course_pick_)] : -1;
    }
    void cycle_course_filter() {
        const int keep = highlighted_course(), fallback = course_pick_;
        course_filter_ = (course_filter_ + 1) % kCourseFilterCount;
        rebuild_course_view(keep, fallback);
    }
    void cycle_course_sort() {
        const int keep = highlighted_course(), fallback = course_pick_;
        course_sort_ = (course_sort_ + 1) % kCourseSortCount;
        rebuild_course_view(keep, fallback);
    }
    void clear_course_filter_sort() {
        if (course_filter_ == 0 && course_sort_ == 0) return;
        const int keep = highlighted_course(), fallback = course_pick_;
        course_filter_ = course_sort_ = 0;
        rebuild_course_view(keep, fallback);
    }
    void update_courses(MenuInput& m) {
        if (courses_.empty()) return back_to_lobby();
        bool back = false;
        row_pointer(course_pick_, [&](int row, int, bool cross) {
            if (row == -1) { // the footer's back button
                back = true;
                return false;
            }
            if (row < -1) { // a filter/sort/clear chip (see CourseChip)
                if (row == -1 - kChipFilter) cycle_course_filter();
                else if (row == -1 - kChipSort) cycle_course_sort();
                else if (row == -1 - kChipClear) clear_course_filter_sort();
                return page() == Page::Courses;
            }
            if (cross) choose_course(row);
            return page() == Page::Courses;
        }, int(course_view_.size()), &back);
        if (page() != Page::Courses) return;
        if (back || m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle)) return back_to_lobby();
        if (m.pressed(PadButton::Down)) cycle_course_filter();
        if (m.pressed(PadButton::Up)) cycle_course_sort();
        if (m.pressed(PadButton::Square)) clear_course_filter_sort();
        const int n = int(course_view_.size());
        int step = m.horizontal();
        if (m.pressed(PadButton::L1)) step = -10;
        if (m.pressed(PadButton::R1)) step = 10;
        if (step && n > 0) course_pick_ = std::clamp(course_pick_ + step, 0, n - 1);
        if (m.pressed(PadButton::Cross) && n > 0) choose_course(course_pick_);
    }
    // `pos` is a position in course_view_; the chosen course is its index into courses_.
    void choose_course(int pos) {
        if (pos < 0 || pos >= int(course_view_.size())) return;
        course_sel_ = course_view_[size_t(pos)];
        settings_changed();
        remember();
        back_to_lobby();
    }
    // A clickable filter/sort/clear chip at (x, y); returns the x after it.
    float course_chip(Ui& ui, float x, float y, const std::string& label, int arg, bool active) {
        const gt3r::UiRect r{x, y, Ui::text_width(label) + 16, 15};
        const bool hot = gt3r::hovering(pointer_, r);
        ui.fill_round(r.x, r.y, r.w, r.h, 3, hot ? colors::kHighlight : colors::kPanel);
        ui.frame_round(r.x, r.y, r.w, r.h, 3, 1, hot || active ? colors::kAccent : colors::kOutline);
        ui.text(r.x + 8, r.y + 4, label, hot || active ? colors::kAccent : colors::kText);
        hits_.add(r, kHitFooter, arg);
        ui.touch_first(r);
        return r.right() + 6;
    }
    void render_courses(Ui& ui) {
        ui.fill(0, 20, Ui::kWidth, Ui::kHeight - 36, colors::kBackground);
        themed_header(ui, "COURSE SELECT", "The host chooses the course", kBlue);
        const int n = int(course_view_.size());
        if (n == 0) {
            // Nothing matches the filter: a clean panel; the chips and footer below still work.
            ui.fill_round(150, 96, 340, 132, 6, colors::kPanel);
            ui.frame_round(150, 96, 340, 132, 6, 1, colors::kOutline);
            const std::string title = "NO COURSES MATCH";
            ui.text_big((Ui::kWidth - Ui::text_width(title, 2)) / 2, 122, title, 2, colors::kText);
            ui.text_center_in(150, 340, 162,
                              std::string("Filter: ") + kCourseFilters[course_filter_] + " (0 of " +
                                  std::to_string(courses_.size()) + ")",
                              colors::kDim);
            ui.text_center_in(150, 340, 182, "{Down}: filter   {Up}: sort   {Square}: clear", colors::kDim);
        } else if (course_pick_ >= 0 && course_pick_ < n) {
            const int real = course_view_[size_t(course_pick_)];
            const gt3r::LobbyCourse& c = courses_[size_t(real)];
            const TrackPreview::Info info = track_.info(app_, c.label);
            // The neighbours' pictures ready before the selection reaches them.
            for (int d : {-2, -1, 1, 2})
                if (course_pick_ + d >= 0 && course_pick_ + d < n)
                    track_.preload(app_, courses_[size_t(course_view_[size_t(course_pick_ + d)])].label);
            // The photo big; the map alone on a panel when the disc has no photo for the course.
            const SDL_FRect photo{0, 20, float(Ui::kWidth), 232};
            if (!track_.draw_photo(app_, c.label, photo)) {
                ui.fill_round(170, 36, 300, 200, 5, colors::kPanel);
                if (!track_.draw(app_, c.label, {178, 44, 284, 184}))
                    ui.text_center_in(170, 300, 130, "No picture for this course", colors::kDim);
            } else {
                // The map outline over the photo's top-left corner.
                ui.fill_round(12, 30, 148, 148, 5, gt3r::Color{8, 10, 16, 150});
                (void)track_.draw(app_, c.label, {18, 36, 136, 136});
                // The course's logo top-right (the framed photo already carries its own).
                if (!info.framed) (void)track_.draw_logo(app_, c.label, {472, 30, 156, 66});
            }
            // The name big over the photo's foot, on a dark band so it reads on any picture.
            ui.fill(0, 216, Ui::kWidth, 36, gt3r::Color{8, 10, 16, 215});
            const std::string name = Ui::clip(c.name, 560);
            const int scale = Ui::text_width(name, 3) <= 600 ? 3 : 2;
            ui.text_big((Ui::kWidth - Ui::text_width(name, scale)) / 2, 216 + (scale == 3 ? 6 : 10), name, scale,
                        colors::kText);
            // Name, length and place in the view.
            ui.fill(0, 252, Ui::kWidth, 92, colors::kBackground);
            std::string line = c.name;
            if (info.length_m > 0) {
                char length[64];
                std::snprintf(length, sizeof length, "   Length %.3f km (%.3f miles)", info.length_m / 1000.0f,
                              info.length_m / 1609.344f);
                line += length;
            }
            ui.text(16, 254, Ui::clip(line, 500), colors::kText);
            if (real == course_sel_) ui.text(16 + Ui::text_width(Ui::clip(line, 500)) + 12, 254, "Chosen",
                                             colors::kGood);
            ui.text_right(Ui::kWidth - 16, 254,
                          std::to_string(course_pick_ + 1) + " of " + std::to_string(n), colors::kDim);
            // The thumbnail strip, the highlighted course marked and kept in view.
            if (course_pick_ < course_top_) course_top_ = course_pick_;
            if (course_pick_ >= course_top_ + kCourseStrip) course_top_ = course_pick_ - kCourseStrip + 1;
            course_top_ = std::clamp(course_top_, 0, std::max(0, n - kCourseStrip));
            constexpr float thumb_w = 64, thumb_h = 40, gap = 6, strip_y = 285;
            const float strip_x = (Ui::kWidth - (kCourseStrip * thumb_w + (kCourseStrip - 1) * gap)) / 2;
            for (int k = 0; k < kCourseStrip && course_top_ + k < n; ++k) {
                const int pos = course_top_ + k;
                const int i = course_view_[size_t(pos)];
                const float x = strip_x + float(k) * (thumb_w + gap);
                ui.fill_round(x - 2, strip_y - 2, thumb_w + 4, thumb_h + 4, 3,
                              pos == course_pick_ ? colors::kAccent : colors::kPanel);
                if (!track_.draw_thumb(app_, courses_[size_t(i)].label, {x, strip_y, thumb_w, thumb_h})) {
                    ui.fill(x, strip_y, thumb_w, thumb_h, colors::kHighlight);
                    ui.text_center_in(x, thumb_w, strip_y + thumb_h / 2 - 5, "No picture", colors::kDim);
                }
                ui.text_center_in(x - 2, thumb_w + 4, strip_y + thumb_h + 5,
                                  Ui::clip(courses_[size_t(i)].name, thumb_w + 4),
                                  pos == course_pick_ ? colors::kAccent : colors::kDim);
                hits_.add(gt3r::UiRect{x - 2, strip_y - 2, thumb_w + 4, thumb_h + 18}, kHitRow, pos);
            }
            if (course_top_ > 0) ui.text(strip_x - 14, strip_y + 14, "<", colors::kDim);
            if (course_top_ + kCourseStrip < n) ui.text(strip_x + kCourseStrip * (thumb_w + gap) + 4, strip_y + 14,
                                                        ">", colors::kDim);
        }
        // The filter/sort/clear chips, with the match count, between the name line and the strip.
        float chip_x = 16;
        chip_x = course_chip(ui, chip_x, 267,
                             std::string("Filter: ") + kCourseFilters[course_filter_] + " (" + std::to_string(n) + ")",
                             kChipFilter, course_filter_ != 0);
        chip_x = course_chip(ui, chip_x, 267, std::string("Sort: ") + kCourseSorts[course_sort_], kChipSort,
                             course_sort_ != 0);
        chip_x = course_chip(ui, chip_x, 267, "Clear", kChipClear, false);
        ui.text(chip_x + 2, 271,
                Ui::clip("{Down}: filter  {Up}: sort  {Square}: clear", Ui::kWidth - 16 - chip_x - 2), colors::kDim);
        gt3r::footer_actions(ui,
                             "{Left/Right}: course  {Down}: filter  {Up}: sort  {Square}: clear  {Cross}: race here  "
                             "{L1}/{R1}: by ten",
                             {{"{Triangle}: back to the lobby", 0}}, hits_, kHitFooter, pointer_);
    }

    void update_rules(MenuInput& m) {
        bool back = false;
        row_pointer(rules_sel_, [&](int row, int h, bool cross) {
            if (row < 0) row = kRBack, cross = true;
            rules_action(row, h, cross);
            return page() == Page::CarRules;
        }, kRRows, &back);
        if (page() != Page::CarRules) return;
        rules_sel_ = (rules_sel_ + m.vertical() + kRRows) % kRRows;
        if (back || m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle)) return rules_action(kRBack, 0, true);
        const int h = m.horizontal();
        const bool cross = m.pressed(PadButton::Cross);
        if (h || cross) rules_action(rules_sel_, h, cross);
    }
    void rules_action(int row, int h, bool cross) {
        if (row == kRBack) {
            if (cross) back_to_lobby(kCarRules);
            return;
        }
        if (!net::lobby().host() || (!h && !cross)) return;
        switch (row) {
        case kRPower: limits_.max_power = u16(std::clamp(int(limits_.max_power) + 25 * (h ? h : 1), 0, 1500)); break;
        case kRGarage: limits_.garage_cars = !limits_.garage_cars; break;
        case kRAnyCar: limits_.any_car = !limits_.any_car; break;
        case kRNitrous: limits_.no_nitrous = !limits_.no_nitrous; break;
        case kRCpuTires: { // their own, then each kind in turn
            const int n = net::kTireKinds + 1;
            limits_.cpu_tire = (limits_.cpu_tire + 1 + (h < 0 ? n - 1 : 1)) % n - 1;
            break;
        }
        default: return;
        }
        settings_changed();
        remember();
    }
    void render_rules(Ui& ui) {
        net::Lobby& l = net::lobby();
        const bool host = l.host();
        const net::LobbyLimits& r = host ? limits_ : l.host_member().limits;
        ui.fill(0, 20, Ui::kWidth, Ui::kHeight - 36, colors::kBackground);
        themed_header(ui, "CAR RULES", host ? "Which cars may race in your lobby" : "The host sets them", kRed);
        ui.text(24, 30, host ? "Every car must meet these rules before its player can ready up."
                             : "Your car must meet these rules before you can ready up.",
                colors::kDim);
        const std::string values[kRRows] = {r.max_power ? "Up to " + power_text(r.max_power) : std::string("No limit"),
                                            r.garage_cars ? "Allowed, with their parts and settings" : "Not allowed",
                                            r.no_nitrous ? "Off for every car" : "Allowed",
                                            r.any_car ? "Every car" : "Each player's favorites",
                                            r.cpu_tire >= 0 ? tire_name(r.cpu_tire) : std::string("Their own"), ""};
        const char* labels[kRRows] = {"Power limit", "Garage cars", "Nitrous", "Cars", "CPU tires", "Back to the lobby"};
        static const char* const kHelp[kRRows] = {"The car's power as it races, its parts and settings counted.",
                                                  "Gran Turismo mode's cars from your saved game.",
                                                  "Garage cars' nitrous kits: off makes them race without it.",
                                                  "Each player's favorites alone, or every car of the disc.",
                                                  "The tires the CPU cars race on (a car that cannot have them keeps its own).", ""};
        for (int i = 0; i < kRRows; ++i)
            draw_row(ui, i, 52 + float(i) * 18 + (i == kRBack ? 6 : 0), i == rules_sel_, labels[i], values[i], host || i == kRBack,
                     host && i != kRBack, 160, 620);
        if (kHelp[rules_sel_][0]) ui.text(36, 52 + float(kRRows) * 18 + 14, kHelp[rules_sel_], colors::kDim);
        const std::string why = ready_problem();
        ui.text(36, 52 + float(kRRows) * 18 + 32, Ui::clip(car_text() + (why.empty() ? std::string(" is allowed") : ": " + why), 580),
                why.empty() ? colors::kGood : colors::kBad);
        gt3r::footer_actions(ui, host ? "{Up/Down}: choose   {Left/Right}: change" : "{Up/Down}: choose",
                             {{"{Triangle}: back to the lobby", 0}}, hits_, kHitFooter, pointer_);
    }

    void update_tires(MenuInput& m) {
        bool back = false;
        row_pointer(tires_sel_, [&](int row, int h, bool cross) {
            if (row < 0) row = kTBack, cross = true;
            tires_action(row, h, cross);
            return page() == Page::Tires;
        }, kTRows, &back);
        if (page() != Page::Tires) return;
        tires_sel_ = (tires_sel_ + m.vertical() + kTRows) % kTRows;
        if (back || m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle)) return tires_action(kTBack, 0, true);
        const int h = m.horizontal();
        const bool cross = m.pressed(PadButton::Cross);
        if (h || cross) tires_action(tires_sel_, h, cross);
    }
    void tires_action(int row, int h, bool cross) {
        if (row == kTBack) {
            if (cross) back_to_lobby(kAllowedTires);
            return;
        }
        if (!net::lobby().host() || (!h && !cross)) return;
        if (row == kTAll) {
            if (!cross) return;
            limits_.tires = net::kAllTires;
        } else if (row >= 0 && row < net::kTireKinds) {
            limits_.tires ^= u16(1u << row);
        } else {
            return;
        }
        settings_changed();
        remember();
    }
    void render_tires(Ui& ui) {
        net::Lobby& l = net::lobby();
        const bool host = l.host();
        const u16 mask = host ? limits_.tires : l.host_member().limits.tires;
        ui.fill(0, 20, Ui::kWidth, Ui::kHeight - 36, colors::kBackground);
        themed_header(ui, "ALLOWED TIRES", host ? "Which tires players may race on" : "The host sets them", kRed);
        ui.text(24, 30, "Both axles' tires must be allowed. Dirt and snow courses put every car on dirt or snow tires.", colors::kDim);
        const std::array<int, 2> mine = our_tires();
        const std::vector<int> choices = tire_choices();
        for (int i = 0; i < kTRows; ++i) {
            const float y = 46 + float(i) * 16 + (i >= kTAll ? 6 : 0);
            std::string label, value, hint;
            if (i < net::kTireKinds) {
                label = tire_name(i), value = (mask >> i) & 1 ? "Allowed" : "Not allowed";
                if (i == mine[0] || i == mine[1]) hint = "On your car";
                else if (!choice_.label.empty() && std::find(choices.begin(), choices.end(), i) == choices.end()) hint = "Not for your car";
            } else {
                label = i == kTAll ? "Allow all tires" : "Back to the lobby";
            }
            draw_row(ui, i, y, i == tires_sel_, label, value, host || i == kTBack, host && i < net::kTireKinds, 250, 620, 0, hint);
        }
        gt3r::footer_actions(ui, host ? "{Up/Down}: choose   {Left/Right} or {Cross}: allow or not" : "{Up/Down}: choose",
                             {{"{Triangle}: back to the lobby", 0}}, hits_, kHitFooter, pointer_);
    }

    // ---- View cars & track: read-only pages over the lobby (everyone's car in 3D; the host's
    // course). Nothing here announces or changes anything; the session runs on underneath, so the
    // cards follow players joining, changing car and readying up, and a race starting closes them.

    struct ViewEntry {
        std::string name, status;
        std::optional<net::CarChoice> choice;
        bool mine = false, blocked = false, choosing = false;
    };
    std::vector<ViewEntry> view_entries() {
        net::Lobby& l = net::lobby();
        std::vector<ViewEntry> out;
        for (int i = 0; i < l.count(); ++i) {
            ViewEntry e;
            e.mine = i == l.my_index();
            e.name = e.mine ? "You" : l.name(i);
            if (e.name.empty()) e.name = "Player " + std::to_string(i + 1);
            const net::Member& m = l.member(i);
            e.choice = m.choice;
            e.choosing = !m.choice;
            const bool ready = m.sequence >= 8 && m.choice && m.sync == l.round();
            e.status = i == 0 ? "HOST" : ready ? "READY" : m.choice ? "Waiting" : l.heard(i) ? "Choosing" : "Joining";
            e.blocked = !l.car_problem(i).empty();
            out.push_back(std::move(e));
        }
        const int cpu = l.host() ? cpu_count_ : int(l.session().settings().cpu.size());
        for (int i = 0; i < cpu; ++i) {
            ViewEntry e;
            e.name = "CPU " + std::to_string(i + 1), e.status = "CPU";
            if (l.host() && size_t(i) < cpu_choices_.size()) e.choice = cpu_choices_[size_t(i)];
            else if (const Bytes* info = l.session().car_info(u8(gt3r::net::kCpuId + i)))
                if (const std::optional<net::Member> member = net::decode_member(*info); member) e.choice = member->choice;
            e.choosing = !e.choice;
            out.push_back(std::move(e));
        }
        return out;
    }
    // A car's power (PS) and weight (kg) as raced, worked out once per car (CarBuilder's figures
    // through the lobby's callbacks; the stock figures when those are not set).
    std::pair<int, int> figures_of(const net::CarChoice& c) {
        std::string key = c.label + (c.garage ? "/g" : "/d");
        if (c.garage) key.append(reinterpret_cast<const char*>(c.equipment.bytes.data()), c.equipment.bytes.size());
        if (const auto it = figures_.find(key); it != figures_.end()) return it->second;
        net::Lobby& l = net::lobby();
        int power = l.power_of ? l.power_of(c) : 0; // as raced (a garage car's tuned figure): kept as is
        int weight = l.weight_of ? l.weight_of(c) : 0;
        if (c.garage && (!power || !weight)) // (once a car: the figures are kept)
            LOG_WARN("Online: the garage car %s's figures as built could not be worked out (power %d, weight %d): the stock car's shown",
                     c.label.c_str(), power, weight);
        if ((!power || !weight) && cars_) {
            // Stock fallback: the catalogued figure the picker shows (display_ps), not the showroom
            // peak, which can differ sharply (CLK-LM: ~608 PS catalogued, 797 PS showroom). The
            // showroom figure only when the disc catalogues none (the 1886 cars).
            if (!power) power = cars_->display_ps(c.label);
            if (!power || !weight) {
                const CarCatalog::Stats s = cars_->stats(c.label);
                if (!power) power = int(std::lround(s.power_ps));
                if (!weight) weight = int(std::lround(s.weight_kg));
            }
        }
        if (figures_.size() > 64) figures_.clear();
        return figures_[key] = {power, weight};
    }
    // A card's lines: the car, its figures as raced (a garage car's tuned; the catalog's when they cannot be worked out), its
    // color and settings.
    struct CardTexts {
        std::string car, stats, detail;
    };
    CardTexts card_texts(const net::CarChoice& c) {
        CardTexts t;
        t.car = (c.garage ? "Garage: " : "") + (cars_ ? cars_->name(c.label) : c.label);
        const auto [power, weight] = figures_of(c);
        if (power > 0) t.stats = std::to_string(int(std::lround(power * 0.98619f))) + " HP";
        if (cars_) {
            const int tuned = net::lobby().top_speed_of ? net::lobby().top_speed_of(c) : 0;
            const float kmh = tuned > 0 ? float(tuned) : cars_->stats(c.label).top_speed_kmh;
            if (kmh > 0) t.stats += (t.stats.empty() ? "" : "  ") + std::to_string(int(std::lround(kmh))) + " km/h est.";
        }
        if (weight > 0) t.stats += (t.stats.empty() ? "" : "  ") + std::to_string(weight) + " kg";
        if (const std::vector<CarCatalog::Paint>* paints = paints_of(c.label); paints && c.paint < paints->size()) t.detail = (*paints)[c.paint].name;
        t.detail += (t.detail.empty() ? "" : "  ") + std::string(c.automatic ? "AT" : "MT");
        if (c.asm_on) t.detail += "  ASM";
        if (c.tcs_on) t.detail += "  TCS";
        return t;
    }
    bool view_back(MenuInput& m) {
        bool back = false;
        int sel = 0;
        row_pointer(sel, [&](int, int, bool) {
            back = true;
            return false;
        }, 1, &back);
        return back || m.pressed(PadButton::Triangle) || m.pressed(PadButton::Circle);
    }
    void update_view_cars(MenuInput& m) {
        if (view_back(m)) return back_to_lobby(kViewCars);
        if (m.horizontal() || m.pressed(PadButton::L1) || m.pressed(PadButton::R1)) return open_page(Page::ViewTrack);
        const int count = int(view_entries().size());
        const int pages = std::max(1, (count + 5) / 6);
        view_top_ = std::clamp(view_top_ + m.vertical(), 0, pages - 1);
    }
    void render_view_cars(Ui& ui) {
        const std::vector<ViewEntry> entries = view_entries();
        const int pages = std::max(1, (int(entries.size()) + 5) / 6);
        view_top_ = std::clamp(view_top_, 0, pages - 1);
        ui.fill(0, 20, Ui::kWidth, Ui::kHeight - 36, colors::kBackground);
        themed_header(ui, "VIEW CARS",
                      std::to_string(entries.size()) + (entries.size() == 1 ? " car" : " cars") +
                          (pages > 1 ? "  page " + std::to_string(view_top_ + 1) + " of " + std::to_string(pages) : ""),
                      kBlue);
        const float card_w = 200, card_h = 140, gap = 8, x0 = 20, y0 = 40;
        std::vector<CarPreview3D::Card> cards;
        for (int slot = 0; slot < 6; ++slot) {
            const int i = view_top_ * 6 + slot;
            if (i >= int(entries.size())) break;
            const ViewEntry& e = entries[size_t(i)];
            const float x = x0 + float(slot % 3) * (card_w + gap), y = y0 + float(slot / 3) * (card_h + gap);
            ui.fill_round(x, y, card_w, card_h, 5, colors::kPanel);
            if (e.mine) ui.frame_round(x, y, card_w, card_h, 5, 1.5f, colors::kAccent);
            ui.text(x + 8, y + 5, Ui::clip(e.name, card_w - 70), e.mine ? colors::kAccent : colors::kText);
            ui.text_right(x + card_w - 8, y + 5, e.status,
                          e.status == "READY" ? colors::kGood : e.blocked ? colors::kBad : colors::kDim);
            if (e.choice && !e.choice->label.empty())
                cards.push_back({e.choice->label, e.choice->paint, {x + 8, y + 20, card_w - 16, 74}, false});
            else
                cards.push_back({"", 0, {x + 8, y + 20, card_w - 16, 74}, false});
        }
        grid_preview_.draw_grid(app_, cards);
        for (int slot = 0; slot < int(cards.size()); ++slot) {
            const int i = view_top_ * 6 + slot;
            const ViewEntry& e = entries[size_t(i)];
            const float x = x0 + float(slot % 3) * (card_w + gap), y = y0 + float(slot / 3) * (card_h + gap);
            if (!e.choice || e.choice->label.empty()) {
                ui.text_center_in(x, card_w, y + 52, e.choosing ? "Choosing a car" : "No car yet", colors::kDim);
                continue;
            }
            if (!cards[size_t(slot)].modeled) {
                const float pic_h = 64, pic_w = pic_h * 5.0f / 3.0f;
                (void)grid_icons_[size_t(slot)].draw_scaled(app_, e.choice->label, x + (card_w - pic_w) / 2, y + 24, pic_h);
            }
            const CardTexts texts = card_texts(*e.choice);
            ui.text(x + 8, y + 98, Ui::clip(texts.car, card_w - 16), e.blocked ? colors::kBad : colors::kAccent);
            ui.text(x + 8, y + 112, Ui::clip(texts.stats, card_w - 16), colors::kText);
            ui.text(x + 8, y + 125, Ui::clip(texts.detail, card_w - 16), colors::kDim);
        }
        gt3r::footer_actions(ui, pages > 1 ? "{Up/Down}: page   {Left/Right}: view track" : "{Left/Right}: view track",
                             {{"{Triangle}: back to lobby", 0}}, hits_, kHitFooter, pointer_);
    }

    std::string course_name(const std::string& label) const {
        for (const gt3r::LobbyCourse& c : courses_)
            if (c.label == label || c.label == "_" + label || "_" + c.label == label) return c.name;
        return label;
    }
    void update_view_track(MenuInput& m) {
        if (view_back(m)) return back_to_lobby(kViewCars);
        if (m.horizontal() || m.pressed(PadButton::L1) || m.pressed(PadButton::R1)) return open_page(Page::ViewCars);
        if (net::lobby().host() && m.pressed(PadButton::Cross)) open_course_page();
    }
    void render_view_track(Ui& ui) {
        net::Lobby& l = net::lobby();
        const bool host = l.host();
        const std::string label = host ? course_label() : shown_course();
        const net::RaceRules& rules = host ? rules_ : l.host_member().rules;
        const net::LobbyLimits& limits = host ? limits_ : l.host_member().limits;
        ui.fill(0, 20, Ui::kWidth, Ui::kHeight - 36, colors::kBackground);
        themed_header(ui, "VIEW TRACK", host ? "Your course" : "The host's course", kBlue);
        // The course photo big on the left, its map outline over the top-left corner and its
        // name along the foot; the map alone when the disc has no photo for it.
        const TrackPreview::Info info = track_.info(app_, label);
        if (track_.draw_photo(app_, label, {20, 40, 360, 288})) {
            ui.fill_round(28, 48, 132, 132, 5, gt3r::Color{8, 10, 16, 150});
            (void)track_.draw(app_, label, {34, 54, 120, 120});
            if (!info.framed) (void)track_.draw_logo(app_, label, {238, 48, 134, 56});
            ui.fill(20, 296, 360, 32, gt3r::Color{8, 10, 16, 215});
            ui.text(28, 304, Ui::clip(course_name(label), 344), colors::kText);
        } else {
            ui.fill_round(20, 40, 360, 288, 5, colors::kPanel);
            ui.text(28, 46, Ui::clip(course_name(label), 344), colors::kAccent);
            if (!track_.draw(app_, label, {28, 64, 344, 256}))
                ui.text_center_in(20, 360, 180, "No map picture for this course", colors::kDim);
        }
        // The race's terms and your car, on the right.
        const float x = 392, w = 228;
        ui.fill_round(x, 40, w, 168, 5, colors::kPanel);
        float y = 48;
        auto row = [&](const std::string& name, const std::string& value) {
            ui.text(x + 8, y, name, colors::kDim);
            ui.text_right(x + w - 8, y, Ui::clip(value, w - 96), colors::kText);
            y += 15;
        };
        char length[32];
        if (info.length_m > 0) {
            std::snprintf(length, sizeof length, "%.2f km", info.length_m / 1000.0f);
            row("Length", length);
        }
        row("Laps", std::to_string(rules.laps));
        row("Tire wear", rules.tire_wear ? "On" : "Off");
        static const char* const kBoostNames[] = {"None", "Weak", "Strong"};
        row("Boost", kBoostNames[std::clamp(rules.boost, 0, 2)]);
        row("Power limit", limits.max_power ? "Up to " + power_text(limits.max_power) : "No limit");
        row("Cars", limits.any_car ? "Every car" : "Favorites only");
        row("Garage cars", limits.garage_cars ? "Allowed" : "Not allowed");
        row("Tires", tire_rule_text(limits.tires));
        if (limits.cpu_tire >= 0) row("CPU tires", tire_name(limits.cpu_tire));
        row("Players", std::to_string(l.count()) + " / " + std::to_string(host ? player_limit_ : l.host_member().player_limit));
        const int cpu = host ? cpu_count_ : int(l.session().settings().cpu.size());
        if (cpu > 0) row("CPU cars", std::to_string(cpu));
        // Your car under the terms.
        ui.fill_round(x, 216, w, 112, 5, colors::kPanel);
        ui.text(x + 8, 222, "YOUR CAR", colors::kDim);
        if (!choice_.label.empty()) {
            if (!card_preview_.draw(app_, choice_.label, choice_.paint, {x + 8, 236, w - 16, 62})) {
                const float pic_h = 56, pic_w = pic_h * 5.0f / 3.0f;
                (void)card_icon_.draw_scaled(app_, choice_.label, x + (w - pic_w) / 2, 238, pic_h);
            }
            ui.text(x + 8, 302, Ui::clip(car_text(), w - 16), colors::kAccent);
            const auto [power, weight] = figures_of(choice_);
            std::string stats;
            if (power > 0) stats = std::to_string(int(std::lround(power * 0.98619f))) + " HP";
            if (weight > 0) stats += (stats.empty() ? "" : "  ") + std::to_string(weight) + " kg";
            const std::string why = ready_problem();
            ui.text(x + 8, 315, Ui::clip(why.empty() ? stats : why, w - 16), why.empty() ? colors::kText : colors::kBad);
        }
        gt3r::footer_actions(ui, host ? "{Left/Right}: view cars   {Cross}: change course" : "{Left/Right}: view cars",
                             {{"{Triangle}: back to lobby", 0}}, hits_, kHitFooter, pointer_);
    }

    void remember_side(gt3r::IniDocument& cfg) override {
        cfg.set("online", "max_power", std::to_string(limits_.max_power));
        cfg.set("online", "lobby_name", lobby_name_);
        cfg.set("online", "lobby_private", lobby_private_ ? "1" : "0");
        cfg.set("online", "spectators", spectators_ ? "1" : "0");
        cfg.set("online", "garage_cars", limits_.garage_cars ? "1" : "0");
        cfg.set("online", "any_car", limits_.any_car ? "1" : "0");
        cfg.set("online", "no_nitrous", limits_.no_nitrous ? "1" : "0");
        cfg.set("online", "allowed_tires", std::to_string(limits_.tires));
        cfg.set("online", "cpu_tire", std::to_string(limits_.cpu_tire));
        cfg.set("online", "tire_wear", rules_.tire_wear ? "1" : "0");
        cfg.set("online", "boost", std::to_string(rules_.boost));
        cfg.set("online", "player_limit", std::to_string(player_limit_));
        cfg.set("online", "cpu_count", std::to_string(cpu_count_));
        for (size_t i = 0; i < cpu_choices_.size(); ++i) {
            cfg.set("online", "cpu_car_" + std::to_string(i + 1), cpu_choices_[i].label);
            cfg.set("online", "cpu_paint_" + std::to_string(i + 1), std::to_string(cpu_choices_[i].paint));
        }
        if (!choice_.garage) cfg.set("online", "car", choice_.label), cfg.set("online", "paint", std::to_string(choice_.paint));
        if (!choice_.garage) cfg.set("online", "tire", std::to_string(choice_.tire));
        cfg.set("online", "gearbox", choice_.automatic ? "at" : "mt");
        cfg.set("online", "asm", choice_.asm_on ? "1" : "0");
        cfg.set("online", "tcs", choice_.tcs_on ? "1" : "0");
    }

    std::string roster_extra_title() const override {
        const size_t count = net::lobby().session().settings().cpu.size();
        return count ? " + " + std::to_string(count) + (count == 1 ? " CPU" : " CPU cars") : "";
    }
    int roster_extra_count() const override { return int(net::lobby().session().settings().cpu.size()); }
    std::vector<gt3r::RosterExtra> roster_extras(int first, int end) override {
        std::vector<gt3r::RosterExtra> out;
        net::Lobby& l = net::lobby();
        const int count = int(l.session().settings().cpu.size());
        for (int i = std::max(0, first); i < std::min(end, count); ++i) {
            gt3r::RosterExtra row;
            row.name = "CPU " + std::to_string(i + 1), row.status = "CPU";
            std::optional<net::CarChoice> choice;
            if (l.host() && size_t(i) < cpu_choices_.size()) choice = cpu_choices_[size_t(i)];
            else if (const Bytes* info = l.session().car_info(u8(gt3r::net::kCpuId + i)))
                if (const std::optional<net::Member> member = net::decode_member(*info); member) choice = member->choice;
            if (choice) {
                row.car = cars_ ? cars_->name(choice->label) : choice->label;
                if (const auto* paints = paints_of(choice->label); paints && choice->paint < paints->size()) {
                    const auto& rgb = (*paints)[choice->paint].rgb;
                    row.rgb = u32(rgb[0]) | u32(rgb[1]) << 8 | u32(rgb[2]) << 16;
                }
            }
            out.push_back(std::move(row));
        }
        return out;
    }

    // ---- Our car.

    std::string car_text() const {
        if (choice_.label.empty()) return "";
        return (choice_.garage ? "Garage: " : "") + (cars_ ? cars_->name(choice_.label) : choice_.label);
    }
    const std::vector<CarCatalog::Paint>* paints_of(const std::string& label) {
        if (!cars_ || label.empty() || !cars_->find(label)) return nullptr;
        return &cars_->paints(label);
    }
    // The garage's cars the host lets race (their places in garage_).
    std::vector<int> usable_garage() const {
        std::vector<int> out;
        if (!net::lobby().host_member().limits.garage_cars) return out;
        for (size_t k = 0; k < garage_.size(); ++k)
            if (net::lobby().patch_problem(garage_[k].choice.label).empty()) out.push_back(int(k));
        return out;
    }
    // A garage car (its place in garage_), or the disc car last chosen.
    void take_garage(int at) {
        const bool automatic = choice_.automatic, asm_on = choice_.asm_on, tcs_on = choice_.tcs_on;
        if (at == kDiscCar) {
            choice_.garage = false, choice_.equipment = {}, choice_.condition = {};
            choice_.label = disc_label_.empty() ? choice_.label : disc_label_, choice_.paint = disc_paint_, choice_.tire = disc_tire_;
        } else {
            if (!choice_.garage) disc_label_ = choice_.label, disc_paint_ = choice_.paint, disc_tire_ = choice_.tire;
            choice_ = garage_[size_t(at)].choice;
        }
        garage_at_ = at;
        choice_.automatic = automatic, choice_.asm_on = asm_on, choice_.tcs_on = tcs_on;
        menu::driving_aids(rt_.game(), choice_);
    }
    void open_car_picker() {
        if (!cars_) return;
        favorites_ = merged_favorites(app_.config(), rt_.game().favorite_cars);
        CarPickerOptions o;
        o.title = "ONLINE BATTLE: YOUR CAR";
        o.favorites = rt_.game().favorite_cars;
        o.now = {choice_.garage ? disc_label_ : choice_.label, choice_.garage ? disc_paint_ : choice_.paint};
        // (the favorites alone when the host says so; not the PSP patch's cars while a player lacks it)
        const bool any = net::lobby().host_member().limits.any_car;
        std::set<std::string> favorites(favorites_.begin(), favorites_.end());
        o.allowed = [any, favorites](const CarCatalog::Car& c) { return (any || favorites.count(c.label) > 0) && net::lobby().patch_problem(c.label).empty(); };
        o.keep_open = [](App&) {
            net::Lobby& l = net::lobby();
            l.poll();
            return !l.closed() && (!l.active() || l.session().in_lobby());
        };
        // The Garage tab: the garage's cars the host lets race, chosen as built.
        const std::vector<int> garage = usable_garage();
        for (int k : garage) {
            const net::CarChoice& c = garage_[size_t(k)].choice;
            const auto [power, weight] = figures_of(c); // (as built: its tuned parts)
            const int kmh = net::lobby().top_speed_of ? net::lobby().top_speed_of(c) : 0;
            o.garage.push_back({c.label, c.paint, "", k, power, weight, float(kmh)});
        }
        o.garage_chosen = [this, garage](int i) {
            take_garage(garage[size_t(i)]);
            announce();
            remember();
        };
        show_picker(std::move(o), [this](const PickedCar& c) {
            take_garage(kDiscCar);
            const bool same = choice_.label == c.label;
            choice_.label = c.label, choice_.paint = u8(std::clamp(c.paint, 0, 127));
            if (!same) {
                const std::vector<int> ok = tire_choices();
                if (std::find(ok.begin(), ok.end(), choice_.tire) == ok.end()) choice_.tire = -1;
                onto_allowed_tires();
            }
            disc_label_ = choice_.label, disc_paint_ = choice_.paint, disc_tire_ = choice_.tire;
            announce();
            remember();
        });
    }
    net::CarChoice with_digest() const {
        net::CarChoice c = choice_;
        if (net::lobby().digest_car) c.digest = net::lobby().digest_car(c);
        return c;
    }
    // Our record: our car, ready or not; the host's settings too.
    void announce() {
        net::Lobby& l = net::lobby();
        if (!l.active() && !l.session().active()) return;
        const net::CarChoice c = with_digest();
        const bool host = l.session().is_host();
        const int sequence = ready_ || starting_ ? 8 : 2;
        l.change([&](net::Member& m) {
            m.choice = c, m.sequence = sequence;
            if (host) m.rules = rules_, m.limits = limits_, m.course = course_label(), m.player_limit = player_limit_, m.lobby_name = lobby_name_;
        });
        publish_directory();
    }

    void refresh_directory() {
        internet_offset_ = 0;
        const std::string disc = app_.disc() ? net::online_disc(app_.disc()->info()).value_or(rv::OnlineDisc{}).id : std::string();
        net::relay_directory().browse(online_server(app_.config()), disc, internet_offset_);
    }
    void publish_directory() {
        net::Lobby& l = net::lobby();
        if (!l.host() || lobby_private_ || !l.session().via_server() || l.session().code().empty() || !app_.disc()) {
            // (whoever published it: the race's own listing too, left from a race run in this lobby)
            if (l.host()) net::relay_directory().withdraw();
            directory_published_ = false;
            return;
        }
        net::DirectoryLobby listing;
        listing.relay = l.session().server_text();
        listing.code = l.session().code();
        listing.name = shown_lobby_name();
        listing.disc = net::online_disc(app_.disc()->info()).value_or(rv::OnlineDisc{}).id;
        listing.track = course_label();
        for (const gt3r::LobbyCourse& course : courses_)
            if (course.label == listing.track || course.label == "_" + listing.track) { listing.track_name = course.name; break; }
        for (int i = 0; i < l.count(); ++i)
            if (!l.name(i).empty()) listing.players.push_back(l.name(i));
        listing.player_limit = l.host_member().player_limit;
        listing.racing = l.racing();
        net::relay_directory().publish(std::move(listing));
        directory_published_ = true;
    }
    int index_of(u8 id) const {
        net::Lobby& l = net::lobby();
        for (int i = 0; i < l.count(); ++i)
            if (l.id_of(i) == id) return i;
        return -1;
    }

    // ---- The race.

    void race(net::OnlineRace online) {
        face_close_lists();
        RaceStart start;
        start.course = online.course;
        const net::RaceCar& mine = online.cars[size_t(std::max(0, online.ours))];
        start.car = mine.label, start.paint = int(mine.paint), start.cars = int(online.cars.size()), start.laps = online.rules.laps;
        start.online = std::make_shared<const net::OnlineRace>(std::move(online));
        start.options = rt_.game().options;
        start.playlist = playlist_ = playlist_from(rt_.game().bgm_playlist);
        if (audio::AppSound* sound = app_.sound()) sound->menu().stop_music(), sound->menu().stop_stream();
        try {
            app_.push(make_race_screen(app_, start));
            begin_race();
        } catch (const std::exception& e) {
            LOG_WARN("Online: the race: %s", e.what());
            back_from_race(); // (the lobby services its session again)
            status(std::string("The race could not be started: ") + e.what(), true);
        }
    }

    std::string power_text(int ps) const { return std::to_string(int(float(ps) * power_factor_ + 0.5f)) + " " + power_name_; }
    std::string limits_text(const net::LobbyLimits& l) const {
        std::string t = l.any_car ? "Any car" : "Favorites only";
        if (l.max_power) t += ", up to " + power_text(l.max_power);
        if (!l.garage_cars) t += ", no garage cars";
        else if (l.no_nitrous) t += ", no nitrous";
        return t;
    }

    // ---- Tires.

    // A kind's name: the race's word Tire_NN.
    std::string tire_name(int kind) const {
        char key[16];
        std::snprintf(key, sizeof key, "Tire_%02d", kind);
        if (words_) {
            if (const std::string* s = words_->find("RaceDisplay", key); s && can_show(*s)) return *s;
            for (const std::string& page : words_->pages())
                if (const std::string* s = words_->find(page, key); s && can_show(*s)) return *s;
        }
        return "Tire kind " + std::to_string(kind);
    }
    std::string tire_rule_text(u16 mask) const {
        int n = 0, one = -1;
        for (int k = 0; k < net::kTireKinds; ++k)
            if ((mask >> k) & 1) ++n, one = k;
        if (n == net::kTireKinds) return "All tires";
        if (n == 0) return "None";
        if (n == 1) return tire_name(one) + " only";
        return std::to_string(n) + " of " + std::to_string(net::kTireKinds) + " kinds";
    }
    static bool tires_allowed(const std::array<int, 2>& t, u16 mask) {
        for (int k : t)
            if (k >= 0 && !((mask >> k) & 1)) return false;
        return true;
    }
    // Our car's tires and the kinds it can have (net::CarBuilder's), built again when the car changes.
    std::string tire_key() const {
        std::string k = choice_.label + '/' + std::to_string(choice_.tire) + (choice_.garage ? "/g" : "/d");
        if (choice_.garage) k.append(reinterpret_cast<const char*>(choice_.equipment.bytes.data()), choice_.equipment.bytes.size());
        return k;
    }
    std::array<int, 2> our_tires() const {
        const net::Lobby& l = net::lobby();
        if (choice_.label.empty() || !l.tires_of) return {-1, -1};
        if (const std::string k = tire_key(); k != tires_key_) tires_key_ = k, tires_ = l.tires_of(choice_);
        return tires_;
    }
    std::vector<int> tire_choices() const {
        const net::Lobby& l = net::lobby();
        if (choice_.label.empty() || !l.tire_choices) return {};
        if (const std::string k = choice_.label + (choice_.garage ? tire_key() : std::string()); k != choices_key_)
            choices_key_ = k, choices_ = l.tire_choices(choice_);
        return choices_;
    }
    // An arcade car, not ready, whose tires the host does not allow: onto the allowed kind nearest its own (the softer of
    // two as near; false: unchanged).
    bool onto_allowed_tires() {
        if (ready_ || choice_.garage || choice_.label.empty()) return false;
        const u16 mask = net::lobby().host_member().limits.tires;
        const std::array<int, 2> now = our_tires();
        if (tires_allowed(now, mask)) return false;
        const std::vector<int> ok = allowed_tire_choices(mask);
        if (ok.empty()) return false;
        int best = ok.front();
        for (int k : ok)
            if (std::abs(k - now[0]) <= std::abs(best - now[0])) best = k;
        choice_.tire = best;
        return true;
    }
    std::vector<int> allowed_tire_choices(u16 mask) const {
        std::vector<int> out;
        for (int k : tire_choices())
            if ((mask >> k) & 1) out.push_back(k);
        return out;
    }

    // ---- The menu pages (lobby_face.h, docs/specs/lobby-pages.md): the same lobby shown and steered by the game's menu script.
    // face_view gives them the page the lobby is at, face_act does what the player asked by the lobby's own actions; the pages
    // above are what is shown without them.

    // Lists of the menu pages alone: the first page's local network, the room's race rules and car settings.
    enum class FaceList { None, Local, Rules, CarSettings };
    enum FaceHome { kHCreate, kHInternet, kHCode, kHLocal, kHAddress, kHName, kHServer, kHLeave };
    enum FaceCommand { kCCourse, kCLaps, kCRules, kCCar, kCColor, kCCarSettings };
    enum FaceRule { kFName, kFListed, kFWatch, kFGhost, kFWear, kFBoost, kFLimit, kFCpu, kFLineup, kFCarRules, kFTires };
    enum FaceCarRow { kFCTires, kFCGearbox, kFCAsm, kFCTcs };
    static constexpr int kFaceCpu = 1000;
    static constexpr int kGhostMs[] = {0, 80, 100, 150, 200, 300}; // (the engine's steps)
    struct Question {
        std::string title, text, line1, line2, yes, no;
        std::function<void()> act;
    };

    bool face_wanted(App& app) {
        if (face_ || face_tried_) return face_ != nullptr;
        face_tried_ = true;
        if (!LobbyFace::wanted(app)) return false;
        face_ = std::make_unique<LobbyFace>(
            app, face_view(), [this](const std::string& list, int index, const std::string& verb, int arg) { face_act(list, index, verb, arg); },
            [this](const std::string& name, const SDL_FRect& at) { face_picture(name, at); });
        if (!face_->error().empty()) face_.reset();
        return face_ != nullptr;
    }
    bool face_typing() const { return editing_ || name_typing_ || chat_open_ || search_text_.typing; }
    void face_close_lists() {
        end_search();
        picker_.reset(), face_ask_.reset(), face_list_ = FaceList::None;
        close_chat();
    }

    void face_update(App& app, double dt) {
        if (face_exit_) {
            face_->update(app, dt, face_view(), false);
            if (face_->finished() || !face_->error().empty()) app.pop();
            return;
        }
        // A text being typed has the pad, the keys and the pointer.
        if (name_typing_) edit_lobby_name(app);
        else if (search_text_.typing) edit_search(app);
        else face_chat(app);
        gt3r::MenuInput none;
        if (!editing_) pointer_.clear(); // (the script has it: nothing of the lobby's own pages is on screen)
        lobby_update(editing_ ? app.menu() : none);
        if (in_race_) return;
        if (!editing_) pointer_.clear();
        if (!status_.empty() && std::chrono::steady_clock::now() - status_at_ > std::chrono::seconds(5)) status_.clear();
        // What the session's state closes: the pickers and lists of a room left, the first page's of a room entered.
        if (picker_ && (picker_->done() || page() != picker_page_ || !net::lobby().session().in_lobby())) end_search(), picker_.reset();
        if (page() == kPageStart ? face_list_ != FaceList::Local : face_list_ == FaceList::Local) face_list_ = FaceList::None;
        if (page() == kPageStart && face_ask_) face_ask_.reset();
        if (picker_ && picker_->take_search()) begin_search();

        const bool typing = face_typing();
        const bool typed = std::exchange(face_typed_, typing);
        if (typed && !typing) app.menu().suppress(); // (the press that ended it is no menu input)
        const bool keys = !typing && !typed;
        face_->update(app, dt, face_view(), keys);
        if (!face_->error().empty()) face_close_lists(), face_.reset(); // the lobby's own pages go on
    }
    void face_render(App& app, Ui& ui) {
        face_->render(app, ui);
        if (keyboard_.is_open()) keyboard_.draw(ui, edit_target());
        if (chat_keys_.is_open()) chat_keys_.draw(ui, chat_input_);
        if (name_keys_.is_open()) name_keys_.draw(ui, lobby_name_);
        if (search_text_.keys.is_open() && picker_) search_text_.keys.draw(ui, picker_->query());
    }
    // True when a text took the event (the lobby name's is on_event's, the first page's texts lobby_event's).
    bool face_event(App& app, const SDL_Event& e) {
        if (search_text_.typing && picker_) {
            if (e.type == SDL_EVENT_TEXT_INPUT) search_text_.keys.close();
            if (search_text_.keys.is_open()) return true;
            const std::string before = picker_->query();
            const gt3r::TextKeyboard::Result r = gt3r::text_field_event(e, picker_->query(), false);
            if (picker_->query() != before) picker_->searched(); // (the results follow the typing)
            if (r != gt3r::TextKeyboard::Result::None) search_text_.typed = r;
            return true;
        }
        if (chat_open_) {
            if (e.type == SDL_EVENT_TEXT_INPUT) chat_keys_.close(); // a real keyboard types instead
            if (chat_keys_.is_open()) return true;
            const gt3r::TextKeyboard::Result r = gt3r::text_field_event(e, chat_input_, false);
            if (r == gt3r::TextKeyboard::Result::Done && !net::clean_chat_text(chat_input_).empty()) send_chat_text(chat_input_), chat_input_.clear();
            else if (r != gt3r::TextKeyboard::Result::None) close_chat();
            return true;
        }
        if (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_T && !e.key.repeat && !editing_ && face_room()) return chat_open_request_ = true;
        (void)app;
        return false;
    }
    bool face_room() const { return page() == kPageLobby && !picker_ && face_list_ == FaceList::None && !face_ask_ && !discord_; }
    void face_chat(App& app) {
        if (!chat_open_) {
            if (std::exchange(chat_open_request_, false) && face_room()) {
                open_chat();
                if (game_keyboard()) chat_keys_.open("Chat", "Send", false);
                app.menu().suppress();
            }
            return;
        }
        if (page() != kPageLobby) return close_chat();
        if (chat_keys_.is_open()) {
            const gt3r::TextKeyboard::Result r = chat_keys_.update(app.menu(), app_.pointer(), chat_input_);
            if (r == gt3r::TextKeyboard::Result::Done) send_chat_text(chat_input_), chat_input_.clear();
            if (r != gt3r::TextKeyboard::Result::None) close_chat();
            return;
        }
        bool away = false; // a click finishes, as elsewhere
        for (const gt3r::PointerInput::Action& a : app_.pointer()) away = away || a.kind == gt3r::PointerInput::Action::Kind::Click || a.kind == gt3r::PointerInput::Action::Kind::Back;
        if (away || app.menu().pressed(PadButton::Triangle)) close_chat();
    }

    // The picker's search.
    void begin_search() {
        search_text_.typing = true, search_text_.started = false, search_text_.typed = gt3r::TextKeyboard::Result::None;
        if (game_keyboard()) search_text_.keys.open("Find a car", "OK", false);
    }
    void end_search() {
        if (!search_text_.typing) return;
        search_text_.typing = false;
        search_text_.keys.close();
        if (search_text_.window) gt3r::stop_text_input(search_text_.window), search_text_.window = nullptr;
    }
    void edit_search(App& app) {
        if (!picker_) return end_search();
        if (!search_text_.started) {
            search_text_.started = true, search_text_.window = SDL_GetRenderWindow(app.renderer());
            gt3r::start_text_input(search_text_.window, game_keyboard());
            return; // (the press that opened it is not its first key)
        }
        gt3r::TextKeyboard::Result r = std::exchange(search_text_.typed, gt3r::TextKeyboard::Result::None);
        if (search_text_.keys.is_open()) {
            const std::string before = picker_->query();
            if (const gt3r::TextKeyboard::Result pressed = search_text_.keys.update(app.menu(), app_.pointer(), picker_->query()); pressed != gt3r::TextKeyboard::Result::None) r = pressed;
            if (picker_->query() != before) picker_->searched();
        } else
            for (const gt3r::PointerInput::Action& a : app_.pointer())
                if (a.kind == gt3r::PointerInput::Action::Kind::Click) r = gt3r::TextKeyboard::Result::Done;
        if (r != gt3r::TextKeyboard::Result::None) end_search();
    }

    // ---- What the pages show.

    static menu::LobbyRow face_row(std::string label, std::string value = "", std::string note = "") {
        menu::LobbyRow r;
        r.label = std::move(label), r.value = std::move(value), r.note = std::move(note);
        return r;
    }
    // A row with a value among `names`: Left / Right step it, Cross offers them.
    static menu::LobbyRow face_choice(std::string label, std::vector<std::string> names, int now, std::string note, bool enabled) {
        menu::LobbyRow r = face_row(std::move(label), now >= 0 && size_t(now) < names.size() ? names[size_t(now)] : "", std::move(note));
        r.enabled = r.arrows = enabled, r.choice = now;
        if (enabled) r.choices = std::move(names);
        return r;
    }
    static menu::LobbyRow face_opens(std::string label, std::string value, std::string note) {
        menu::LobbyRow r = face_row(std::move(label), std::move(value), std::move(note));
        r.opens = true;
        return r;
    }
    static int face_rgb(const std::array<u8, 3>& c) { return int(c[0]) | int(c[1]) << 8 | int(c[2]) << 16; }
    static std::vector<std::string> on_off() { return {"Off", "On"}; }

    menu::LobbyView face_view() {
        menu::LobbyView v;
        auto& t = v.text;
        if (face_exit_) {
            t["page"] = "exit";
            return v;
        }
        // Over the page: a message, a question, the text being typed (the on-screen keyboard shows its own).
        t["message"] = status_, v.number["message_bad"] = status_bad_;
        if (discord_) {
            const bool leaves = net::lobby().session().active(), other = discord_->link && other_server(discord_->server);
            t["ask_title"] = discord_->link ? "Join link" : "Discord";
            t["ask"] = "Join session " + rv::format_code(discord_->code) + "?";
            t["ask_line1"] = other ? "Another relay server, not yours: " + discord_->server : leaves ? "You leave the session you're in now." : "";
            t["ask_line2"] = other && leaves ? "You leave the session you're in now." : "";
            t["ask_yes"] = "Join", t["ask_no"] = leaves ? "Stay" : "Cancel";
        } else if (watch_) {
            t["ask_title"] = "Spectate", t["ask"] = watch_name_.empty() ? rv::format_code(watch_->code()) : watch_name_;
            t["ask_line1"] = watch_text(), t["ask_line2"] = "";
            t["ask_yes"] = "Wait", t["ask_no"] = "Cancel";
        } else if (face_ask_) {
            t["ask_title"] = face_ask_->title, t["ask"] = face_ask_->text, t["ask_line1"] = face_ask_->line1, t["ask_line2"] = face_ask_->line2;
            t["ask_yes"] = face_ask_->yes, t["ask_no"] = face_ask_->no;
        }
        const auto typing = [&](const char* title, const std::string& text) { t["typing"] = title, t["typed"] = text + "_"; };
        if (editing_ && !keyboard_.is_open())
            typing(edit_ == Edit::Address ? "Address:  Enter to finish, Esc to cancel" : edit_ == Edit::Name ? "Your name:  Enter to finish, Esc to cancel"
                   : edit_ == Edit::Code ? "Session code:  Enter to finish, Esc to cancel" : "Relay server:  Enter to finish, Esc to cancel", edit_target());
        else if (name_typing_ && !name_keys_.is_open()) typing("Lobby name:  Enter to finish, Esc to cancel", lobby_name_);
        else if (chat_open_ && !chat_keys_.is_open()) typing("Chat:  Enter to send, Esc to close", chat_input_);
        else if (search_text_.typing && !search_text_.keys.is_open() && picker_) typing("Find a car:  Enter when done", picker_->query());

        if (picker_) return face_picker(v), v;
        switch (page()) {
        case kPageStart:
            if (face_list_ == FaceList::Local) face_local(v);
            else face_home(v);
            break;
        case kPageLobby:
            if (face_list_ == FaceList::Rules) face_rules(v);
            else if (face_list_ == FaceList::CarSettings) face_car_settings(v);
            else face_lobby(v);
            break;
        case Page::InternetLobbies: face_internet(v); break;
        case Page::CarRules: face_limits(v); break;
        case Page::Tires: face_tires(v); break;
        case Page::CpuCars: face_cpu(v); break;
        case Page::Courses: face_courses(v); break;
        case Page::ViewCars: face_cards(v); break;
        default: face_track(v); break;
        }
        return v;
    }
    // A list page of `key`: another key is another list, which opens on row `focus` (or where it was left).
    void face_list(menu::LobbyView& v, const std::string& key, std::string title, std::string subtitle, bool wide, int focus = -1) {
        if (key != face_key_) {
            face_key_ = key, ++face_serial_;
            const auto left = face_at_.find(key);
            face_focus_ = face_row_ = focus >= 0 ? focus : left != face_at_.end() ? left->second : 0;
        }
        v.text["page"] = "list", v.text["title"] = std::move(title), v.text["subtitle"] = std::move(subtitle);
        v.number["wide"] = wide, v.number["page_serial"] = face_serial_, v.number["focus"] = face_focus_;
    }

    void face_home(menu::LobbyView& v) {
        face_key_.clear(), face_at_.clear();
        v.text["page"] = "home";
        const int near = int(start_rows().size());
        menu::LobbyRows rows{
            face_row("Create a Session", server_.empty() ? "Needs a relay server" : "Get a code to share", "Open a lobby and share its code. Codes need no port forwarding."),
            face_row("Internet Lobbies", lobby_browser_value(), "The public lobbies open now."),
            face_row("Join with a Code", code_.empty() ? "Enter a code" : rv::format_code(rv::normalize_code(code_)), "Enter a session's code to join it.   Square: only edit it."),
            face_row("Local Network", near == 0 ? "No lobby found" : near == 1 ? "1 lobby found" : std::to_string(near) + " lobbies found", "The lobbies on your network, or a lobby hosted by address."),
            face_row("Join by Address", address_.empty() ? "Enter an address" : address_, "Enter a host's address to join it.   Square: only edit it."),
            face_row("Name", name_, "Your name as the others see it."),
            face_row("Relay", server_.empty() ? "None" : server_, "The relay server. Players connect directly when they can, or through it."),
            face_row("Exit", "", "Back to the menus.")};
        v.list("home", std::move(rows));
    }
    void face_local(menu::LobbyView& v) {
        face_list(v, "local", "Local Network", "Lobbies on your network", true);
        menu::LobbyRows rows;
        for (const gt3r::LobbyRow& r : start_rows()) rows.push_back(face_row(r.label, r.value, "Join this lobby."));
        rows.push_back(face_row("Host by address", "UDP port " + std::to_string(port_), "Open a lobby others join by your address."));
        v.list("rows", std::move(rows));
    }
    void face_internet(menu::LobbyView& v) {
        const std::string& error = net::relay_directory().error();
        const int total = net::relay_directory().total();
        face_list(v, "internet" + std::to_string(internet_offset_), "Internet Lobbies", !internet_note_.empty() ? internet_note_ : error.empty() ? std::to_string(total) + (total == 1 ? " public lobby on " : " public lobbies on ") + browsed_relay() : error, true, 0);
        face_lobbies_ = internet_lobbies();
        menu::LobbyRows rows;
        for (const net::DirectoryLobby& l : face_lobbies_) {
            const std::string players = std::to_string(l.players.size()) + "/" + std::to_string(l.player_limit) + (l.watchable ? " racing, can be watched" : l.racing ? " racing" : " waiting");
            std::string who;
            for (const std::string& p : l.players) who += (who.empty() ? "" : ", ") + p;
            rows.push_back(face_row(l.name.empty() ? "Public lobby" : l.name, (l.track_name.empty() ? "" : l.track_name + "   ") + players, (l.watchable ? "Watch the race.   " : "Join.   ") + who));
        }
        if (face_lobbies_.empty()) {
            rows.push_back(face_row(error.empty() ? "No public lobbies found yet" : "Could not reach the public lobby directory"));
            rows.back().enabled = false;
        }
        rows.push_back(face_row("Refresh the list", "", "Look on " + browsed_relay() + " again."));
        if (internet_offset_ + net::RelayDirectory::kPageSize < total) rows.push_back(face_row("More lobbies", "", "The list's next page."));
        v.list("rows", std::move(rows));
    }

    void face_lobby(menu::LobbyView& v) {
        face_key_.clear();
        auto& t = v.text;
        auto& n = v.number;
        net::Lobby& l = net::lobby();
        const rv::Session& ns = l.session();
        const bool host = ns.is_host();
        t["page"] = "room", t["title"] = shown_lobby_name();
        std::string head = host ? "Hosting" : "Joined";
        if (!ns.via_server() && host) head += " on port " + std::to_string(ns.port());
        if (!host && ns.rtt_ms() > 0) head += "   ping " + std::to_string(int(ns.rtt_ms())) + " ms";
        const int cpu = roster_extra_count();
        head += "   " + std::to_string(ns.players().size()) + " of " + std::to_string(host ? player_limit_ : l.host_member().player_limit) + " players" + roster_extra_title();
        t["subtitle"] = head;
        if (ns.via_server()) {
            const std::string code = rv::format_code(ns.session_code());
            t["code_label"] = "SESSION CODE", t["code"] = code.empty() ? "Getting a code..." : code;
        }

        menu::LobbyRows players;
        face_players_.clear();
        const u16 ghosts = shown_ghost_ms();
        for (const rv::Player& p : ns.players()) {
            const bool me = int(p.id) == ns.my_id(), ready = p.id == 0 || player_ready(p);
            const gt3r::RosterCar car = roster_car(p);
            menu::LobbyRow r = face_row(p.name, car.text, "See everyone's car.");
            r.mark = me, r.state = ready ? 1 : 0, r.detail = p.id == 0 ? "HOST" : ready ? "Ready" : "Waiting", r.color = car.rgb ? int(*car.rgb & 0xFFFFFF) : -1;
            const std::string warned = host ? warnings_of(ns, p.id) : "";
            r.warn = car.blocked || !warned.empty();
            if (car.blocked)
                if (const int i = index_of(p.id); i >= 0) r.note = "Its car cannot race here: " + l.car_problem(i);
            if (!warned.empty()) r.note = warned;
            if (!me)
                if (const rv::Link link = ns.link(p.id); link.known) {
                    r.extra = std::string(link.direct ? "P2P " : link.relay ? "Relay " : "Host ") + std::to_string(int(link.rtt_ms + 0.5));
                    if (ghosts && link.rtt_ms > ghosts && !r.warn) r.note = "A ghost car in the race: its ping is above the host's limit.";
                }
            if (host && p.id != 0) r.choices = {"View cars", "Remove " + p.name};
            players.push_back(std::move(r));
            face_players_.push_back(p.id);
        }
        int i = 0;
        for (const gt3r::RosterExtra& c : roster_extras(0, cpu)) {
            menu::LobbyRow r = face_row(c.name, c.car.empty() ? "Loading..." : c.car, host ? "A CPU car: see the cars, or choose its car." : "A CPU car.");
            r.detail = c.status, r.state = 2, r.color = c.rgb ? int(*c.rgb & 0xFFFFFF) : -1, r.warn = c.blocked;
            if (host) r.choices = {"View cars", "Choose its car"};
            players.push_back(std::move(r));
            face_players_.push_back(kFaceCpu + i++);
        }
        v.list("players", std::move(players));

        // The bar's commands.
        const std::string problem = ns.joined() ? ready_problem() : "", not_here = ns.joined() ? remote_problem() : "";
        menu::LobbyRows commands;
        commands.push_back(face_row("Course", course_name(host ? course_label() : shown_course()), host ? "Choose the course." : "See the host's course and the race's terms."));
        {
            menu::LobbyRow r = face_row("Laps", std::to_string(host ? laps_ : shown_laps()), host ? "How long the race is." : "The host chooses the laps.");
            r.enabled = host, r.choice = laps_ - 1;
            if (host)
                for (int k = 1; k <= 99; ++k) r.choices.push_back(std::to_string(k) + (k == 1 ? " lap" : " laps"));
            commands.push_back(std::move(r));
        }
        commands.push_back(face_row("Race Rules", limits_text(host ? limits_ : l.host_member().limits), host ? "The lobby, the race's rules and which cars may race." : "The host's rules."));
        {
            menu::LobbyRow r = face_row("Car", "", ready_ ? "Say you are not ready to change your car." : !problem.empty() ? "Your car: " + problem : "Choose your car:  " + car_text());
            r.enabled = !ready_, r.warn = !problem.empty();
            commands.push_back(std::move(r));
        }
        {
            const std::vector<CarCatalog::Paint>* paints = paints_of(choice_.label);
            const std::string name = paints && choice_.paint < paints->size() ? (*paints)[choice_.paint].name : std::string();
            menu::LobbyRow r = face_row("Color", name.empty() ? "Color " + std::to_string(choice_.paint + 1) : name,
                                        choice_.garage ? "A garage car keeps its color." : ready_ ? "Say you are not ready to change the color." : "Choose your car's color.");
            r.enabled = !ready_ && !choice_.garage && paints && !paints->empty(), r.choice = choice_.paint;
            if (r.enabled)
                for (const CarCatalog::Paint& p : *paints) r.choices.push_back(p.name);
            commands.push_back(std::move(r));
        }
        {
            const std::array<int, 2> tires = our_tires();
            menu::LobbyRow r = face_row("Car Settings", (tires[0] >= 0 ? tire_name(tires[0]) + ", " : "") + (choice_.automatic ? "AT" : "MT"), "Your tires, transmission and driving aids.");
            r.warn = !tires_allowed(tires, l.host_member().limits.tires);
            if (r.warn) r.note = "The host does not allow your car's tires.";
            commands.push_back(std::move(r));
        }
        v.list("commands", std::move(commands));

        menu::LobbyRows chat;
        const auto& history = l.chat_history();
        for (size_t k = history.size() > 60 ? history.size() - 60 : 0; k < history.size(); ++k) chat.push_back(face_row(history[k].sender, history[k].text));
        v.list("chat", std::move(chat));
        menu::LobbyRow quick = face_row("Quick Text");
        quick.choices.assign(std::begin(kQuickMessages), std::end(kQuickMessages));
        v.list("quick", {std::move(quick)});

        const std::string wait = rv::relay_wait_text(ns.relay_wait());
        n["host"] = host, n["ready"] = my_ready();
        t["ready_label"] = my_ready() ? "Ready!" : "Ready";
        t["ready_tip"] = my_ready() ? "Not ready after all." : "Say you are ready to race.   Start does it from anywhere here.";
        n["start"] = !wait.empty() || (ns.joined() && everyone_ready());
        t["start_label"] = wait.empty() ? "Start" : "Cancel";
        t["start_tip"] = !wait.empty() ? wait + ": it starts by itself." : everyone_ready() ? "Everyone is ready: start the race." : "Waiting for players.";
        t["note"] = !ns.joined() ? "Connecting..." : !not_here.empty() ? not_here : !problem.empty() ? "Your car: " + problem
                    : !wait.empty() ? wait : host ? (everyone_ready() ? "Everyone is ready" : "Waiting for players") : my_ready() ? "Waiting for the host to start" : "";
    }

    void face_rules(menu::LobbyView& v) {
        net::Lobby& l = net::lobby();
        const bool host = l.host();
        const net::RaceRules& rules = host ? rules_ : l.host_member().rules;
        const char* const theirs = "The host sets it.";
        const auto note = [&](const char* text) { return std::string(host ? text : theirs); };
        face_list(v, "rules", "Race Rules", host ? "Your lobby and its race" : "The host sets them", true);
        menu::LobbyRows rows;
        rows.push_back(face_row("Lobby name", shown_lobby_name(), note("Rename your lobby.")));
        rows.back().enabled = host;
        rows.push_back(face_choice("Lobby list", {"Public", "Private"}, host ? int(lobby_private_) : -1, note("Private: hidden from the lobby lists, joined with the code only."), host));
        if (!host) rows.back().value = "Set by the host";
        rows.push_back(face_choice("Spectators", {"Not allowed", "Allowed"}, host ? int(spectators_) : -1, note("Others may watch your races. Only your connection sends a little more."), host));
        if (!host) rows.back().value = "Set by the host";
        std::vector<std::string> ghosts;
        int ghost = -1;
        for (int ms : kGhostMs) {
            if (ms == shown_ghost_ms()) ghost = int(ghosts.size());
            ghosts.push_back(ms ? "Above " + std::to_string(ms) + " ms ping" : "Never");
        }
        rows.push_back(face_choice("Ghost cars", std::move(ghosts), ghost, note("Players with a slow connection race as ghosts: nobody hits them."), host));
        if (ghost < 0) rows.back().value = "Above " + std::to_string(shown_ghost_ms()) + " ms ping";
        rows.push_back(face_choice("Tire wear", on_off(), rules.tire_wear, note("Tires wear as in Gran Turismo mode."), host));
        rows.push_back(face_choice("Boost", {"None", "Weak", "Strong"}, std::clamp(rules.boost, 0, 2), note("Help for the cars behind."), host));
        std::vector<std::string> limits;
        for (int k = 2; k <= net::kMaxLobbyPlayers; ++k) limits.push_back(std::to_string(k) + " players");
        rows.push_back(face_choice("Player limit", std::move(limits), (host ? player_limit_ : l.host_member().player_limit) - 2, note("The most players, you included."), host));
        const int cpu = host ? cpu_count_ : roster_extra_count();
        std::vector<std::string> counts;
        for (int k = 0; k <= std::max(cpu, host ? cpu_limit() : cpu); ++k) counts.push_back(k ? std::to_string(k) : "None");
        rows.push_back(face_choice("CPU cars", std::move(counts), cpu, note("Cars the host's machine drives, up to 32 cars in all."), host));
        rows.push_back(face_opens("CPU lineup", cpu ? std::to_string(cpu) + (cpu == 1 ? " car" : " cars") : "None", host ? "Choose each CPU car." : "See the CPU cars."));
        rows.push_back(face_opens("Car rules", limits_text(host ? limits_ : l.host_member().limits), "Which cars may race."));
        rows.push_back(face_opens("Allowed tires", tire_rule_text(host ? limits_.tires : l.host_member().limits.tires), "Which tires cars may race on."));
        v.list("rows", std::move(rows));
    }
    void face_car_settings(menu::LobbyView& v) {
        const u16 mask = net::lobby().host_member().limits.tires;
        face_list(v, "car", "Car Settings", car_text(), true);
        menu::LobbyRows rows;
        const std::array<int, 2> t = our_tires();
        const std::vector<int> ok = allowed_tire_choices(mask);
        std::vector<std::string> names;
        for (int k : ok) names.push_back(tire_name(k));
        const bool open = !ready_ && !choice_.garage && !ok.empty(), allowed = tires_allowed(t, mask);
        rows.push_back(face_choice("Tires", std::move(names), int(std::find(ok.begin(), ok.end(), t[0]) - ok.begin()),
                                   choice_.garage ? "A garage car races on the tires it has." : !allowed ? "The host does not allow these tires."
                                   : ready_       ? "Say you are not ready to change your tires." : "The tires the host allows for your car.", open));
        rows.back().value = t[0] >= 0 ? tire_name(t[0]) + (t[1] >= 0 && t[1] != t[0] ? " / " + tire_name(t[1]) + " (rear)" : "") : "-";
        rows.back().warn = !allowed;
        rows.push_back(face_choice("Transmission", {"Automatic", "Manual"}, !choice_.automatic, "Who shifts the gears.", true));
        rows.push_back(face_choice("Stability (ASM)", on_off(), choice_.asm_on, "Active stability management.", true));
        rows.push_back(face_choice("Traction (TCS)", on_off(), choice_.tcs_on, "Traction control.", true));
        v.list("rows", std::move(rows));
    }
    void face_limits(menu::LobbyView& v) {
        const bool host = net::lobby().host();
        const net::LobbyLimits& r = host ? limits_ : net::lobby().host_member().limits;
        face_list(v, "limits", "Car Rules", host ? "Every car must meet them before its player can be ready" : "The host sets them", true);
        std::vector<std::string> powers{"No limit"}, tires{"Their own"};
        for (int ps = 25; ps <= 1500; ps += 25) powers.push_back("Up to " + power_text(ps));
        for (int k = 0; k < net::kTireKinds; ++k) tires.push_back(tire_name(k));
        menu::LobbyRows rows;
        rows.push_back(face_choice("Power limit", std::move(powers), (r.max_power + 12) / 25, "The car's power as it races, its parts and settings counted.", host));
        if (r.max_power) rows.back().value = "Up to " + power_text(r.max_power);
        rows.push_back(face_choice("Garage cars", {"Not allowed", "Allowed"}, r.garage_cars, "Gran Turismo mode's cars from a saved game, with their parts and settings.", host));
        rows.push_back(face_choice("Nitrous", {"Allowed", "Off for every car"}, r.no_nitrous, "Garage cars' nitrous kits: off makes them race without it.", host));
        rows.push_back(face_choice("Cars", {"Each player's favorites", "Every car"}, r.any_car, "Each player's favorites alone, or every car of the disc.", host));
        rows.push_back(face_choice("CPU tires", std::move(tires), r.cpu_tire + 1, "The tires the CPU cars race on (a car that cannot have them keeps its own).", host));
        const std::string why = ready_problem();
        rows.push_back(face_row("Your car", why.empty() ? "Allowed" : why, car_text()));
        rows.back().warn = !why.empty();
        v.list("rows", std::move(rows));
    }
    void face_tires(menu::LobbyView& v) {
        const bool host = net::lobby().host();
        const u16 mask = host ? limits_.tires : net::lobby().host_member().limits.tires;
        face_list(v, "tires", "Allowed Tires", host ? "Which tires cars may race on" : "The host sets them", true);
        const std::array<int, 2> mine = our_tires();
        const std::vector<int> ours = tire_choices();
        menu::LobbyRows rows;
        for (int k = 0; k < net::kTireKinds; ++k) {
            rows.push_back(face_choice(tire_name(k), {"Not allowed", "Allowed"}, (mask >> k) & 1, "Both axles' tires count. Dirt and snow courses use their own.", host));
            if (k == mine[0] || k == mine[1]) rows.back().detail = "on your car";
            else if (!choice_.label.empty() && std::find(ours.begin(), ours.end(), k) == ours.end()) rows.back().detail = "not for your car";
        }
        rows.push_back(face_row("Allow all tires", "", "Every kind again."));
        rows.back().enabled = host;
        v.list("rows", std::move(rows));
    }

    void face_pane_car(menu::LobbyView& v, const net::CarChoice& c) {
        const CardTexts texts = card_texts(c);
        v.number["pane"] = 2;
        v.text["pane_name"] = texts.car, v.text["pane_line0"] = texts.stats, v.text["pane_line1"] = texts.detail;
    }
    std::optional<net::CarChoice> cpu_choice(int i) {
        net::Lobby& l = net::lobby();
        if (i < 0) return std::nullopt;
        if (l.host()) return size_t(i) < cpu_choices_.size() && i < cpu_count_ ? std::optional(cpu_choices_[size_t(i)]) : std::nullopt;
        if (i >= roster_extra_count()) return std::nullopt;
        if (const Bytes* data = l.session().car_info(u8(rv::kCpuId + i)))
            if (const std::optional<net::Member> member = net::decode_member(*data)) return member->choice;
        return std::nullopt;
    }
    void face_cpu(menu::LobbyView& v) {
        const bool host = net::lobby().host();
        const int count = host ? cpu_count_ : roster_extra_count();
        face_list(v, "cpu", "CPU Lineup", host ? "Choose each CPU car" : "The host's CPU cars", false);
        menu::LobbyRows rows;
        for (int i = 0; i < count; ++i) {
            const std::optional<net::CarChoice> c = cpu_choice(i);
            menu::LobbyRow r = face_row("CPU " + std::to_string(i + 1), !c ? "Loading..." : cars_ ? cars_->name(c->label) : c->label, host ? "Choose its car." : "");
            r.opens = host;
            rows.push_back(std::move(r));
        }
        if (rows.empty()) rows.push_back(face_row("No CPU cars", "", host ? "Set how many in the race rules." : "")), rows.back().enabled = false;
        v.list("rows", std::move(rows));
        if (const std::optional<net::CarChoice> c = cpu_choice(face_row_)) face_pane_car(v, *c);
    }

    void face_pane_course(menu::LobbyView& v, const std::string& label) {
        const TrackPreview::Info info = track_.info(app_, label);
        v.number["pane"] = 1;
        v.text["pane_name"] = course_name(label);
        if (info.length_m > 0) {
            char length[64];
            std::snprintf(length, sizeof length, "%.3f km  (%.3f miles)", info.length_m / 1000.0f, info.length_m / 1609.344f);
            v.text["pane_line0"] = length;
        }
    }
    // The course the pages show a picture of.
    std::string face_course() const {
        if (page() == Page::Courses)
            return highlighted_course() >= 0 && face_row_ >= 2 ? courses_[size_t(highlighted_course())].label : course_label();
        return net::lobby().host() ? course_label() : shown_course();
    }
    void face_courses(menu::LobbyView& v) {
        // The filter, the sort, then the courses of the view (course_view_).
        face_list(v, "courses", "Course Selection", std::to_string(course_view_.size()) + " of " + std::to_string(courses_.size()) + " courses", false, course_view_.empty() ? 0 : course_pick_ + 2);
        std::string key = std::to_string(course_filter_) + "/" + std::to_string(course_sort_) + "/" + std::to_string(course_sel_) + "/" + std::to_string(course_view_.size());
        if (!face_courses_ || key != face_courses_key_) {
            menu::LobbyRows rows;
            rows.push_back(face_choice("Show", {std::begin(kCourseFilters), std::end(kCourseFilters)}, course_filter_, "Courses by length, or with a photo.   Square: every course again.", true));
            rows.push_back(face_choice("Sort", {std::begin(kCourseSorts), std::end(kCourseSorts)}, course_sort_, "The courses' order.   Square: the usual one.", true));
            for (int i : course_view_) {
                rows.push_back(face_row(courses_[size_t(i)].name, i == course_sel_ ? "Chosen" : "", "Race here."));
                rows.back().mark = i == course_sel_;
            }
            if (course_view_.empty()) rows.push_back(face_row("No courses match")), rows.back().enabled = false;
            face_courses_ = std::make_shared<const menu::LobbyRows>(std::move(rows)), face_courses_key_ = std::move(key);
        }
        v.lists["rows"] = face_courses_;
        face_pane_course(v, face_course());
    }
    void face_track(menu::LobbyView& v) {
        net::Lobby& l = net::lobby();
        const bool host = l.host();
        const net::RaceRules& rules = host ? rules_ : l.host_member().rules;
        const net::LobbyLimits& limits = host ? limits_ : l.host_member().limits;
        face_list(v, "track", "Track and Terms", host ? "Your course" : "The host's course", false, 0);
        static const char* const kBoostNames[] = {"None", "Weak", "Strong"};
        menu::LobbyRows rows;
        rows.push_back(face_row("Course", course_name(face_course()), host ? "Choose another course." : "The host chooses the course."));
        rows.back().opens = host;
        const auto add = [&](const char* name, std::string value) { rows.push_back(face_row(name, std::move(value))); };
        add("Laps", std::to_string(rules.laps));
        add("Tire wear", rules.tire_wear ? "On" : "Off");
        add("Boost", kBoostNames[std::clamp(rules.boost, 0, 2)]);
        add("Power limit", limits.max_power ? "Up to " + power_text(limits.max_power) : "No limit");
        add("Cars", limits.any_car ? "Every car" : "Favorites only");
        add("Garage cars", limits.garage_cars ? "Allowed" : "Not allowed");
        add("Tires", tire_rule_text(limits.tires));
        if (limits.cpu_tire >= 0) add("CPU tires", tire_name(limits.cpu_tire));
        add("Players", std::to_string(l.count()) + " / " + std::to_string(host ? player_limit_ : l.host_member().player_limit));
        if (const int cpu = host ? cpu_count_ : roster_extra_count(); cpu > 0) add("CPU cars", std::to_string(cpu));
        const std::string why = ready_problem();
        add("Your car", why.empty() ? car_text() : why);
        rows.back().warn = !why.empty(), rows.back().note = car_text();
        v.list("rows", std::move(rows));
        face_pane_course(v, face_course());
    }
    void face_cards(menu::LobbyView& v) {
        face_key_.clear();
        const std::vector<ViewEntry> entries = view_entries();
        const int pages = std::max(1, (int(entries.size()) + 5) / 6);
        view_top_ = std::clamp(view_top_, 0, pages - 1);
        v.text["page"] = "view", v.text["title"] = "Entry List";
        v.text["subtitle"] = std::to_string(entries.size()) + (entries.size() == 1 ? " car" : " cars") + (pages > 1 ? "   page " + std::to_string(view_top_ + 1) + " of " + std::to_string(pages) : "");
        v.number["pages"] = pages;
        menu::LobbyRows cards;
        for (size_t i = size_t(view_top_) * 6; i < entries.size() && cards.size() < 6; ++i) {
            const ViewEntry& e = entries[i];
            menu::LobbyRow r = face_row(e.name);
            r.extra = e.status, r.mark = e.mine, r.warn = e.blocked, r.enabled = e.choice && !e.choice->label.empty();
            if (r.enabled) {
                CardTexts texts = card_texts(*e.choice);
                r.value = std::move(texts.car), r.detail = std::move(texts.stats), r.note = std::move(texts.detail);
            }
            cards.push_back(std::move(r));
        }
        v.list("cards", std::move(cards));
    }
    void face_picker(menu::LobbyView& v) {
        face_list(v, "picker" + std::to_string(picker_->serial()), picker_->title(), picker_->subtitle(), false, picker_->focus_row());
        v.lists["rows"] = picker_->rows();
        const LobbyCarPicker::Car& c = picker_->car();
        if (c.label.empty()) return;
        v.number["pane"] = 2, v.number["bars"] = 1;
        v.text["pane_name"] = c.name;
        for (size_t i = 0; i < c.facts.size() && i < 4; ++i) v.text["pane_line" + std::to_string(i)] = c.facts[i];
        for (size_t i = 0; i < c.bars.size(); ++i) v.number["bar" + std::to_string(i)] = c.bars[i] < 0 ? -1 : int(std::lround(c.bars[i] * 100));
    }

    // The pictures the lobby draws in the script's faces: the course's, the cars'.
    void face_picture(const std::string& name, const SDL_FRect& at) {
        const auto car = [&](const std::string& label, int paint) {
            if (label.empty() || card_preview_.draw(app_, label, paint, at)) return;
            const float h = std::min(at.h, at.w * 0.6f);
            (void)card_icon_.draw_scaled(app_, label, at.x + (at.w - h * 5.0f / 3.0f) / 2, at.y + (at.h - h) / 2, h);
        };
        if (name == "PanePhoto") {
            if (!track_.draw_photo(app_, face_course(), at)) (void)track_.draw(app_, face_course(), at);
        } else if (name == "PaneMap") {
            if (track_.info(app_, face_course()).photo) (void)track_.draw(app_, face_course(), at);
        } else if (name == "PaneLogo") {
            if (const TrackPreview::Info info = track_.info(app_, face_course()); !info.framed) (void)track_.draw_logo(app_, face_course(), at);
        } else if (name == "RoomCar") car(choice_.label, choice_.paint);
        else if (name == "PaneCar") {
            if (picker_) car(picker_->car().label, picker_->car().paint);
            else if (const std::optional<net::CarChoice> c = cpu_choice(face_row_)) car(c->label, c->paint);
        } else if (name.size() == 8 && name.starts_with("Card") && name.ends_with("Car")) {
            // The cards' cars in one picture, with the last card's (the cards behind are drawn by then).
            const std::vector<ViewEntry> entries = view_entries();
            const int first = view_top_ * 6, count = std::clamp(int(entries.size()) - first, 0, 6), slot = name[4] - '0';
            if (slot != count - 1) return;
            const float k = at.w / 180; // (tools/lobby-layout.py: the cards 202 apart, 172 down, three a row)
            std::vector<CarPreview3D::Card> cards;
            for (int i = 0; i < count; ++i) {
                const std::optional<net::CarChoice>& c = entries[size_t(first + i)].choice;
                cards.push_back({c ? c->label : "", c ? int(c->paint) : 0, {at.x + float(i % 3 - slot % 3) * 202 * k, at.y + float(i / 3 - slot / 3) * 172 * k, at.w, at.h}, false});
            }
            grid_preview_.draw_grid(app_, cards);
            for (int i = 0; i < count; ++i)
                if (const CarPreview3D::Card& c = cards[size_t(i)]; !c.modeled && !c.label.empty())
                    (void)grid_icons_[size_t(i)].draw_scaled(app_, c.label, c.dst.x + (c.dst.w - c.dst.h * 5.0f / 3.0f) / 2, c.dst.y, c.dst.h);
        }
    }

    // ---- What the player did.

    static std::string warnings_of(const rv::Session& ns, u8 id) {
        std::string t;
        int n = 0;
        for (const rv::Session::FlagRecord& f : ns.flags())
            if (f.suspect == id) {
                ++n;
                if (t.size() < 80) t += (t.empty() ? "" : "; ") + std::string(rv::flag_text(f.kind)) + " (seen by " + (f.reporter_name.empty() ? "?" : f.reporter_name) + ")";
            }
        return n ? std::to_string(n) + (n == 1 ? " warning: " : " warnings: ") + t : "";
    }

    void face_act(const std::string& list, int i, const std::string& verb, int arg) {
        if (face_exit_) return;
        if (list.empty()) return face_word(verb, arg);
        if (list == "quick") {
            if (verb == "choose" && arg >= 0 && arg < kQuickCount) send_chat_text(kQuickMessages[arg]);
            return;
        }
        if (verb == "refused") return;
        if (list == "home") return face_home_act(i, verb == "other");
        if (list == "commands") return face_command(i, verb, arg);
        if (list == "players") return face_player(i, verb == "choose" ? arg : 0);
        if (list != "rows") return;
        if (picker_) return picker_->act(i, verb, arg);
        if (verb == "focus") {
            face_row_ = face_at_[face_key_] = i;
            if (page() == Page::Courses && i >= 2) course_pick_ = i - 2;
            return;
        }
        if (page() == kPageStart) {
            if (face_list_ != FaceList::Local || verb != "press") return;
            if (const int lan = int(found_.size()); i < lan) start_row_action(i, 0), remember();
            else if (i == lan) start_action(start_index(kHostIp), false);
        } else if (page() == Page::InternetLobbies) face_internet_act(i, verb);
        else if (page() == Page::CarRules) face_limits_act(i, verb, arg);
        else if (page() == Page::Tires) {
            if (verb != "other") tires_action(i, i < kTAll ? 1 : 0, true);
        } else if (page() == Page::CpuCars) {
            if (verb == "press" && net::lobby().host()) open_cpu_car_picker(i);
        } else if (page() == Page::Courses) face_courses_act(i, verb, arg);
        else if (page() == Page::ViewTrack) {
            if (verb == "press" && i == 0 && net::lobby().host()) open_course_page();
        } else if (face_list_ == FaceList::Rules) face_rules_act(i, verb, arg);
        else if (face_list_ == FaceList::CarSettings) face_car_act(i, verb, arg);
    }
    // The choice a verb asks for among `n`, `now` the one it has.
    static int face_pick(const std::string& verb, int arg, int now, int n, bool around) {
        if (verb == "choose") return std::clamp(arg, 0, n - 1);
        const int to = now + (arg < 0 ? -1 : 1);
        return around ? (to + n) % n : std::clamp(to, 0, n - 1);
    }

    void face_word(const std::string& verb, int arg) {
        if (verb == "answer") {
            if (discord_) { // (as update_discord_prompt)
                const DiscordPrompt p = *std::exchange(discord_, std::nullopt);
                if (arg == 1) join_through(p.server, p.code);
                else status(net::lobby().session().active() ? "Stayed in this session" : "Did not join", false);
            } else if (watch_) {
                if (arg != 1) stop_watching();
            } else if (face_ask_) {
                const Question q = *std::exchange(face_ask_, std::nullopt);
                if (arg == 1) q.act();
            }
            return;
        }
        if (verb == "back") return face_back();
        if (page() == Page::ViewCars) {
            if (verb == "page") {
                const int pages = std::max(1, (int(view_entries().size()) + 5) / 6);
                view_top_ = (view_top_ + arg + pages) % pages;
            } else if (verb == "track") open_page(Page::ViewTrack);
            return;
        }
        if (!face_room()) return;
        if (verb == "chat") chat_open_request_ = true;
        else if (verb == "code") {
            // (the one joined, which a lobby of the list or a link did not leave in the player's own text)
            const std::string typed = std::exchange(code_, net::lobby().session().session_code());
            copy_code();
            code_ = typed;
        }
        else if (verb == "ready" || verb == "start") lobby_action(row_of(Slot::Go), 0, true);
    }
    void face_back() {
        if (picker_) {
            picker_->back();
            return;
        }
        switch (page()) {
        case kPageStart:
            if (face_list_ == FaceList::Local) face_list_ = FaceList::None;
            else leave_screen();
            break;
        case kPageLobby:
            if (face_list_ != FaceList::None) face_list_ = FaceList::None;
            else {
                const bool host = net::lobby().session().is_host();
                face_ask_ = Question{"Leave", "Leave this lobby?", host && net::lobby().session().players().size() > 1 ? "It closes for everyone in it." : "", "", "Leave", "Stay", [this] { leave(); }};
            }
            break;
        case Page::InternetLobbies: open_page(kPageStart); break;
        case Page::ViewTrack: open_page(face_from_cards_ ? int(Page::ViewCars) : kPageLobby); break;
        default: back_to_lobby(); break;
        }
    }

    void face_home_act(int i, bool edit_only) {
        switch (i) {
        case kHCreate: start_action(start_index(kCreate), false); break;
        case kHInternet: open_lobby_browser(); break;
        case kHCode: start_action(start_index(kJoinCode), edit_only); break;
        case kHLocal: face_list_ = FaceList::Local; break;
        case kHAddress: start_action(start_index(kJoinIp), edit_only); break;
        case kHName: start_action(start_index(kName), false); break;
        case kHServer: start_action(start_index(kServer), false); break;
        default: leave_screen(); break;
        }
    }
    void face_internet_act(int i, const std::string& verb) {
        if (verb != "press") return;
        const int lobbies = int(face_lobbies_.size()), refresh = std::max(lobbies, 1);
        if (i < lobbies) join_listed(net::DirectoryLobby(face_lobbies_[size_t(i)]));
        else if (i == refresh) internet_note_.clear(), refresh_directory(), status("Looking for lobbies...", false);
        else if (i == refresh + 1) more_internet();
    }

    void face_command(int i, const std::string& verb, int arg) {
        const bool host = net::lobby().host();
        switch (i) {
        case kCCourse:
            face_from_cards_ = false;
            if (host) open_course_page();
            else open_page(Page::ViewTrack);
            break;
        case kCLaps:
            if (!host || verb != "choose") return;
            laps_ = std::clamp(arg + 1, 1, 99);
            settings_changed();
            remember();
            break;
        case kCRules: face_list_ = FaceList::Rules; break;
        case kCCar:
            if (!ready_) open_car_picker();
            break;
        case kCColor: {
            const std::vector<CarCatalog::Paint>* paints = paints_of(choice_.label);
            if (ready_ || choice_.garage || !paints || verb != "choose" || arg < 0 || size_t(arg) >= paints->size()) return;
            choice_.paint = disc_paint_ = u8(arg);
            announce();
            remember();
            break;
        }
        case kCCarSettings: face_list_ = FaceList::CarSettings; break;
        default: break;
        }
    }
    void face_player(int i, int choice) {
        if (i < 0 || size_t(i) >= face_players_.size()) return;
        const int who = face_players_[size_t(i)];
        if (choice == 0) {
            view_top_ = i / 6, face_from_cards_ = true;
            open_page(Page::ViewCars);
        } else if (who >= kFaceCpu) open_cpu_car_picker(who - kFaceCpu);
        else if (const rv::Player* p = net::lobby().session().player(u8(who)); p && net::lobby().session().is_host() && who != 0) {
            face_ask_ = Question{"Remove a player", "Remove " + p->name + " from the lobby?", warnings_of(net::lobby().session(), p->id), "", "Remove", "Cancel", [this, id = p->id] {
                rv::Session& ns = net::lobby().session();
                const rv::Player* gone = ns.player(id); // (it may have left meanwhile)
                if (!ns.is_host() || !gone) return;
                const std::string name = gone->name;
                ns.kick(id);
                status("Removed " + name, false);
            }};
        }
    }

    void face_rules_act(int i, const std::string& verb, int arg) {
        if (verb == "other") return;
        if (i == kFLineup) return open_page(Page::CpuCars);
        if (i == kFCarRules) return open_page(Page::CarRules);
        if (i == kFTires) return open_page(Page::Tires);
        if (!net::lobby().host()) return;
        switch (i) {
        case kFName: return ask_lobby_name();
        case kFListed: return row_action(kLobby, 1, false);
        case kFWatch: return row_action(kSpectators, 1, false);
        case kFGhost: {
            int now = 0;
            for (int k = 0; k < int(std::size(kGhostMs)); ++k)
                if (kGhostMs[k] == ghost_ms_) now = k;
            ghost_ms_ = u16(kGhostMs[face_pick(verb, arg, now, int(std::size(kGhostMs)), false)]);
            break;
        }
        case kFWear: rules_.tire_wear = !rules_.tire_wear; break;
        case kFBoost: rules_.boost = face_pick(verb, arg, rules_.boost, 3, false); break;
        case kFLimit: player_limit_ = 2 + face_pick(verb, arg, player_limit_ - 2, net::kMaxLobbyPlayers - 1, true); break;
        case kFCpu: cpu_count_ = face_pick(verb, arg, cpu_count_, cpu_limit() + 1, false); break;
        default: return;
        }
        settings_changed();
        remember();
    }
    void face_car_act(int i, const std::string& verb, int arg) {
        if (verb == "other") return;
        switch (i) {
        case kFCTires: {
            if (verb != "choose") return row_action(kTires, arg, false);
            const std::vector<int> ok = allowed_tire_choices(net::lobby().host_member().limits.tires);
            if (ready_ || choice_.garage || arg < 0 || size_t(arg) >= ok.size()) return;
            choice_.tire = ok[size_t(arg)];
            announce();
            break;
        }
        case kFCGearbox: row_action(kGearbox, 1, false); break;
        case kFCAsm: row_action(kAsm, 1, false); break;
        case kFCTcs: row_action(kTcs, 1, false); break;
        default: return;
        }
        remember();
    }
    void face_limits_act(int i, const std::string& verb, int arg) {
        if (!net::lobby().host() || verb == "other" || i >= 5) return;
        static constexpr int kRows[] = {kRPower, kRGarage, kRNitrous, kRAnyCar, kRCpuTires};
        if (verb == "choose" && i == 0) limits_.max_power = u16(std::clamp(arg * 25, 0, 1500));
        else if (verb == "choose" && i == 4) limits_.cpu_tire = std::clamp(arg - 1, -1, net::kTireKinds - 1);
        else return rules_action(kRows[i], arg < 0 ? -1 : 1, false);
        settings_changed();
        remember();
    }
    void face_courses_act(int i, const std::string& verb, int arg) {
        if (verb == "other") return clear_course_filter_sort();
        if (i >= 2) {
            if (verb == "press") choose_course(i - 2);
            return;
        }
        const int keep = highlighted_course(), fallback = course_pick_;
        if (i == 0) course_filter_ = face_pick(verb, arg, course_filter_, kCourseFilterCount, true);
        else course_sort_ = face_pick(verb, arg, course_sort_, kCourseSortCount, true);
        rebuild_course_view(keep, fallback);
    }

    App& app_;
    CarIcon card_icon_;
    CarPreview3D card_preview_;
    menu::Runtime& rt_;
    bool available_ = false;
    std::shared_ptr<CarCatalog> cars_;
    std::vector<menu::GarageChoice> garage_;
    std::vector<std::string> favorites_;
    net::Discovery search_, discovery_;
    std::vector<net::FoundLobby> found_;
    u16 internet_offset_ = 0;
    int internet_sel_ = 0;
    std::optional<net::DirectoryLobby> listed_join_; // the listed lobby being joined
    std::string internet_note_;                      // the list's line about the last one tried
    bool directory_published_ = false;
    net::RaceRules rules_;
    net::LobbyLimits limits_;
    net::CarChoice choice_;
    std::string disc_label_; // the disc car last chosen, while a garage car is
    u8 disc_paint_ = 0;
    int disc_tire_ = -1;
    u16 tires_rule_seen_ = net::kAllTires;
    std::optional<menu::TextTable> words_;
    mutable std::string tires_key_, choices_key_;
    mutable std::array<int, 2> tires_{-1, -1};
    mutable std::vector<int> choices_;
    int garage_at_ = kDiscCar;
    std::shared_ptr<audio::RacePlaylist> playlist_; // the last race's music
    bool ready_ = false, starting_ = false, code_written_ = false;
    std::string directory_join_;
    float power_factor_ = 1;
    std::string power_name_ = "PS";
    int player_limit_ = net::kMaxLobbyPlayers;
    std::vector<net::CarChoice> cpu_choices_;
    int cpu_count_ = 0, cpu_sel_ = 0;
    int course_top_ = 0, course_pick_ = 0, cpu_top_ = 0, rules_sel_ = 0, tires_sel_ = 0; // course_*: positions in course_view_
    std::vector<int> course_view_; // course select's shown courses: indices into courses_ (filter applied, sort ordered)
    int course_filter_ = 0, course_sort_ = 0; // into kCourseFilters / kCourseSorts; kept across visits to the page
    int view_top_ = 0;
    CarPreview3D grid_preview_; // the View cars cards' models
    std::array<CarIcon, 6> grid_icons_; // their fallback pictures
    TrackPreview track_; // course maps and lengths
    std::map<std::string, std::pair<int, int>> figures_; // a car as raced: power PS, weight kg
    // Lobby chat (draw_chat).
    bool chat_open_ = false, chat_open_request_ = false;
    std::string chat_input_;
    std::string lobby_name_, name_backup_; // the host's lobby name ("": the host's own name)
    bool lobby_private_ = false;          // kept out of the lobby list: joined with the code only
    bool spectators_ = true;              // the host lets others watch its races (net/spectate.h)
    // The race being watched, or waited for.
    std::shared_ptr<net::Spectator> watch_;
    std::string watch_name_, watch_note_;
    std::map<std::string, std::unique_ptr<net::ServerPackage>> watch_packages_; // the mod cars this disc lacks, on their way
    std::set<std::string> watch_asked_;
    u16 watched_round_ = 0;
    bool name_typing_ = false, name_typing_started_ = false;
    gt3r::TextKeyboard name_keys_;
    gt3r::TextKeyboard::Result name_typed_ = gt3r::TextKeyboard::Result::None;
    SDL_Window* name_window_ = nullptr;
    gt3r::TextKeyboard chat_keys_;
    SDL_Window* chat_window_ = nullptr;
    int chat_quick_ = 0, chat_scroll_ = 0, chat_unread_ = 0, chat_focus_ = 0;
    bool chat_swallow_click_ = false;
    u64 chat_swallow_until_ = 0;
    float chat_drag_y_ = -1, chat_drag_acc_ = 0;
    u64 chat_seen_version_ = 0, chat_preview_until_ = 0;
    // The menu pages (lobby_face.h).
    std::unique_ptr<LobbyFace> face_;
    bool face_tried_ = false, face_exit_ = false, face_typed_ = false, face_from_cards_ = false; // (the last: the track's page was opened from the cars')
    FaceList face_list_ = FaceList::None;
    std::optional<Question> face_ask_;
    std::string face_key_;                // the list shown
    std::map<std::string, int> face_at_;  // where each was left
    int face_serial_ = 0, face_focus_ = 0, face_row_ = 0;
    std::vector<int> face_players_;       // the players' rows: their ids, a CPU car's kFaceCpu + its number
    std::vector<net::DirectoryLobby> face_lobbies_;
    std::shared_ptr<const menu::LobbyRows> face_courses_; // the courses' rows, and what they were made for
    std::string face_courses_key_;
    std::unique_ptr<LobbyCarPicker> picker_;
    int picker_page_ = 0;
    struct {
        bool typing = false, started = false;
        gt3r::TextKeyboard keys;
        gt3r::TextKeyboard::Result typed = gt3r::TextKeyboard::Result::None;
        SDL_Window* window = nullptr;
    } search_text_; // the picker's search
};

} // namespace

std::unique_ptr<Screen> make_online_lobby_screen(App& app, menu::Runtime& rt) { return std::make_unique<OnlineLobbyScreen>(app, rt); }

} // namespace gt4r
