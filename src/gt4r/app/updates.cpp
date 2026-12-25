#include "gt4r/app/updates.h"

#include "gt4r/app/app.h"
#include "gt4r/app/online.h"

#include "base/log.h"
#include "base/config.h"
#include "net/session.h"

#include <algorithm>
#include <cmath>
#include <ctime>

namespace gt4r {

namespace {

namespace rv = gt3r::net;
using Prompt = gt3r::net::UpdatePrompt;

std::string utc_now() {
    char t[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(t, sizeof t, "%Y-%m-%d %H:%M UTC", std::gmtime(&now));
    return t;
}

net::GameVersion read_version(const gt3r::IniDocument& cfg, const char* key) {
    std::optional<net::GameVersion> v = rv::parse_game_version(cfg.get("online", key).value_or(""));
    if (!v) return {};
    v->suffix.clear(); // releases only
    return *v;
}

bool web_url(const std::string& u) { return u.rfind("https://", 0) == 0 || u.rfind("http://", 0) == 0; }

const net::GameVersion& ours() { return net::this_version(); }

} // namespace

Updates& updates() {
    static Updates u;
    return u;
}

bool Updates::enabled(App& app) { return gt3r::to_lower(app.config().get("online", "update_check").value_or("on")) != "off"; }

void Updates::set_enabled(App& app, bool on) {
    app.config().set("online", "update_check", on ? "on" : "off");
    app.save_config();
}

std::string Updates::server(App& app) {
    const std::string s = online_server(app.config());
    return s.empty() ? std::string(kOfferedServer) : s;
}

void Updates::startup(App& app, bool network) {
    const gt3r::IniDocument& cfg = app.config();
    latest_ = read_version(cfg, "update_latest");
    min_online_ = read_version(cfg, "update_min_online");
    dismissed_ = read_version(cfg, "update_dismissed");
    url_ = cfg.get("online", "update_url").value_or("");
    if (!web_url(url_)) url_.clear();
    checked_ = cfg.get("online", "update_checked").value_or("");
    update_due(); // the answer kept may already call for the prompt
    // The online races' server is asked at startup (none when the player chose none).
    const std::string chosen = online_server(cfg);
    if (network && enabled(app) && !chosen.empty()) start(app, chosen);
}

void Updates::check_now(App& app) { start(app, server(app)); }

void Updates::start(App& app, const std::string& server) {
    (void)app;
    state_ = State::Checking;
    error_.clear();
    check_.start(server, ours(), rv::this_platform());
}

void Updates::poll(App& app) {
    std::optional<net::VersionCheck::Result> r = check_.take();
    if (!r) return;
    if (!r->answered) {
        state_ = State::Failed;
        error_ = r->error;
        LOG_INFO("Update check: %s", error_.c_str());
        return;
    }
    set_answer(app, r->answer);
    LOG_INFO("Update check: this is %s; latest %s, online play needs %s%s", ours().to_string().c_str(), latest_.known() ? latest_.number().c_str() : "(none)",
             min_online_.known() ? min_online_.number().c_str() : "any", required() ? " (update required)" : available() ? " (update available)" : "");
}

void Updates::set_answer(App& app, const net::VersionAnswer& a) {
    state_ = State::Done;
    latest_ = a.latest, latest_.suffix.clear();
    min_online_ = a.min_online, min_online_.suffix.clear();
    url_ = web_url(a.url) ? a.url : std::string();
    checked_ = utc_now();
    store(app);
    update_due();
}

// The startup prompt: once per release (not after Later for it, not twice in one run).
void Updates::update_due() {
    const net::GameVersion v = rv::prompt_version(latest_, min_online_);
    startup_due_ = prompt() != Prompt::None && rv::show_startup_prompt(ours(), latest_, min_online_, dismissed_) &&
                   (!shown_.known() || rv::compare_core(v, shown_) > 0);
}

void Updates::store(App& app) {
    gt3r::IniDocument& cfg = app.config();
    cfg.set("online", "update_latest", latest_.known() ? latest_.number() : "");
    cfg.set("online", "update_min_online", min_online_.known() ? min_online_.number() : "");
    cfg.set("online", "update_url", url_);
    cfg.set("online", "update_checked", checked_);
    app.save_config();
}

bool Updates::available() const { return rv::update_available(ours(), latest_); }
bool Updates::required() const { return !rv::meets_minimum(ours(), min_online_); }
// Started by a launcher that installs the releases: only online play's minimum is told (the launcher brings the update).
Prompt Updates::prompt() const {
    const Prompt p = rv::update_prompt(ours(), latest_, min_online_);
    return started_by_launcher() && p != Prompt::Required ? Prompt::None : p;
}
gt3r::net::UpdateLinks Updates::links() const { return rv::update_links(url_, net::this_release_asset()); }

std::string Updates::status_text() const {
    switch (state_) {
    case State::Checking: return "checking...";
    case State::Failed: return "could not check (" + error_ + ")";
    default: break;
    }
    if (!known()) return checked_.empty() ? "not checked yet" : "no release announced";
    if (required()) return "update required to play online: version " + latest_.number();
    if (started_by_launcher()) return "up to date for online play";
    if (available()) return "version " + latest_.number() + " is available";
    return "up to date";
}

namespace {

bool open_url(const std::string& url) {
    if (url.empty()) return false;
    if (!SDL_OpenURL(url.c_str())) {
        LOG_WARN("Could not open %s: %s", url.c_str(), SDL_GetError());
        return false;
    }
    LOG_INFO("Opened %s", url.c_str());
    return true;
}

bool scripted_run = false; // (set by App each frame: a scripted run opens no browser)

} // namespace

bool open_web_page(const std::string& url) {
    if (!scripted_run) return open_url(url);
    LOG_INFO("Scripted run: not opening %s", url.c_str());
    return true;
}

bool Updates::open_download() const { return open_web_page(links().download); }

bool Updates::open_notes() const { return open_web_page(links().notes); }

// --- the dialog ---

void Updates::open_dialog() {
    const Prompt kind = prompt();
    if (kind == Prompt::None) return;
    dialog_.open = true;
    dialog_.kind = kind;
    shown_ = rv::prompt_version(latest_, min_online_);
    startup_due_ = false;
}

void Updates::frame(App& app, bool screen_allows) {
    scripted_run = app.scripted();
    if (startup_due_ && screen_allows && !modal() && app.frame() >= 2) { // (over a screen that has run: its page drawn behind)
        LOG_INFO("Update dialog: %s (frame %d)", prompt() == Prompt::Required ? "update required" : "update available", app.frame());
        open_dialog();
    }
}

void Updates::close_dialog(App& app, bool later) {
    if (later) { // not again at startup until a newer release
        dismissed_ = rv::prompt_version(latest_, min_online_);
        app.config().set("online", "update_dismissed", dismissed_.known() ? dismissed_.number() : "");
        app.save_config();
    }
    dialog_.open = false;
    dialog_.wait_release = true;
}

// The question itself, in the game's dialog box (app/page.h). Release notes leaves it open: asked again.
void Updates::ask(App& app) {
    const bool req = dialog_.kind == Prompt::Required;
    const std::string mine = ours().to_string();
    const net::GameVersion need = min_online_.known() ? min_online_ : latest_;
    PageQuestion::Question q;
    q.title = req ? "Update Required" : "Update Available";
    if (req) q.lines = {"Online play needs GT4 SpecII Revisited " + need.number() + " or newer.", "You have " + mine + ". Offline play is not affected."};
    else q.lines = {"GT4 SpecII Revisited " + latest_.number() + " is available.", "You have " + mine + "."};
    q.on_yes = q.on_no = [this, &app] { close_dialog(app, true); };
    if (!started_by_launcher()) { // (a launcher installs the releases: OK alone)
        const gt3r::net::UpdateLinks l = links();
        q.yes = "Download", q.no = "Later", q.yes_first = true;
        q.on_yes = [this, &app] { open_download(), close_dialog(app, false); };
        if (!l.notes.empty() && l.notes != l.download) q.other = "Release Notes", q.on_other = [this, &app] { open_notes(), ask(app); };
    }
    question_.ask(std::move(q));
}

void Updates::drop_dialog() { question_.close(), dialog_ = {}; }

void Updates::dialog_update(App& app, double dt) {
    const gt3r::MenuInput& m = app.menu();
    if (!dialog_.open) { // closed: until its button is let go
        bool held = false;
        for (PadButton b : {PadButton::Cross, PadButton::Circle, PadButton::Triangle, PadButton::Square, PadButton::Start}) held = held || m.held(b);
        if (!held) dialog_.wait_release = false;
        return;
    }
    if (!question_.open()) ask(app);
    question_.update(app, dt);
}

void Updates::dialog_render(Ui& ui) {
    if (dialog_.open) question_.render(ui);
}

std::string Updates::badge_text() const {
    switch (prompt()) {
    case Prompt::Required: return "Update required for online";
    case Prompt::Available: return "Update available";
    default: return "";
    }
}

} // namespace gt4r
