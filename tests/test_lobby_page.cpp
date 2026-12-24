// The online lobby's pages on the game's menus (menu/lobby_page.h): our own project, run without a disc by a reader that gives it
// empty picture packs, over views made here. How it looks and what the lobby does with it is checked with a disc
// (docs/PLAYING.md, --screen online).

#include "test_framework.h"

#include "base/sha256.h"
#include "gt4r/menu/lobby_page.h"
#include "gt4r/menu/runtime_internal.h"
#include "gt4r/save/host_files.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace gt4r;
using menu::LobbyPage;
using menu::LobbyRow;
using menu::LobbyRows;
using menu::LobbyView;

namespace {

std::string shown(const std::string& s) { return s; }
std::string shown(size_t n) { return std::to_string(n); }
#define CHECK_EQ(a, b)                                                                                    \
    do {                                                                                                  \
        const auto a_ = (a);                                                                              \
        if (!(a_ == (b))) std::printf("  line %d: \"%s\"\n", __LINE__, shown(a_).c_str());                \
        CHECK(a_ == (b));                                                                                 \
    } while (0)

std::optional<Bytes> empty_packs(const std::string& path) {
    if (path.size() < 4 || path.substr(path.size() - 4) != ".gpb") return std::nullopt;
    Bytes pack(16, 0);
    std::memcpy(pack.data(), "gpb1", 4);
    return pack;
}

LobbyRow row(std::string label, std::string value = "", std::string note = "") {
    LobbyRow r;
    r.label = std::move(label), r.value = std::move(value), r.note = std::move(note);
    return r;
}
LobbyRow choice(std::string label, std::vector<std::string> names, int now) {
    LobbyRow r = row(std::move(label), names.at(size_t(now)));
    r.arrows = true, r.choices = std::move(names), r.choice = now;
    return r;
}

LobbyView home() {
    LobbyView v;
    v.text["page"] = "home";
    LobbyRows rows;
    for (const char* name : {"Create", "Internet", "Code", "Local", "Address", "Name", "Relay", "Exit"}) rows.push_back(row(name, "100% it", std::string("About ") + name));
    v.list("home", rows);
    return v;
}
LobbyView list(int serial, LobbyRows rows, int focus = 0, bool wide = true) {
    LobbyView v;
    v.text["page"] = "list", v.text["title"] = "A list";
    v.number["page_serial"] = serial, v.number["focus"] = focus, v.number["wide"] = wide;
    v.list("rows", std::move(rows));
    return v;
}
LobbyView room(int players, bool host) {
    LobbyView v;
    v.text["page"] = "room", v.text["title"] = "Ann's lobby", v.text["code"] = "ABCD-EFGH";
    v.number["host"] = host;
    LobbyRows p, c, chat;
    for (int i = 0; i < players; ++i) {
        p.push_back(row("Player " + std::to_string(i + 1), "Car " + std::to_string(i + 1), "Note " + std::to_string(i + 1)));
        p.back().state = i % 3, p.back().color = 0x102030 * (i % 8), p.back().warn = i == 2;
        if (host && i) p.back().choices = {"View cars", "Remove"};
    }
    for (const char* name : {"Course", "Laps", "Rules", "Car", "Color", "Settings"}) c.push_back(row(name, "value", std::string("Tip ") + name));
    if (host) c[1].choices = {"1 lap", "2 laps", "3 laps"}, c[1].choice = 1;
    else c[1].enabled = false;
    LobbyRow quick = row("Quick");
    quick.choices = {"Ready?", "GG"};
    v.list("players", p), v.list("commands", c), v.list("chat", chat), v.list("quick", {quick});
    return v;
}

struct Lobby {
    LobbyPage page;
    std::unique_ptr<menu::Runtime> rt;
    std::vector<std::string> acts;

    explicit Lobby(LobbyView first, menu::FileReader files = empty_packs) {
        page.on_act = [this](const std::string& list, int index, const std::string& verb, int arg) {
            if (verb != "focus") acts.push_back(list + "/" + std::to_string(index) + "/" + verb + "/" + std::to_string(arg));
        };
        page.show(std::move(first));
        rt = std::make_unique<menu::Runtime>(LobbyPage::reader(std::move(files)));
        rt->boot();
        page.install(*rt);
        rt->start_project(LobbyPage::kProject);
        run(10);
    }
    void run(int frames) {
        for (int i = 0; i < frames; ++i) rt->update();
    }
    void show(LobbyView v, int frames = 120) { page.show(std::move(v)), run(frames); }
    void key(menu::Key k, int frames = 10) { rt->key(k), run(frames); }
    menu::LiveWidget& at(std::initializer_list<const char*> path) {
        std::shared_ptr<menu::LiveWidget> w = rt->open_pages().at(0);
        for (const char* name : path)
            if (w) w = w->child(name);
        if (!w) throw std::runtime_error("no such widget");
        return *w;
    }
    std::string focus() {
        const auto w = rt->open_pages().at(0)->focus.lock();
        return w ? w->name : std::string();
    }
    void focus_on(std::initializer_list<const char*> path) {
        menu::LiveWidget& w = at(path);
        rt->set_focus(*rt->open_pages().at(0), w.self());
        run(3);
    }
    std::string tip() { return at({"ToolTip", "tip"}).data.text("value"); }
    std::string last() { return acts.empty() ? std::string() : acts.back(); }
    static std::string cell(menu::LiveWidget& list, int i, const char* face) {
        const auto& item = list.list_items.at(size_t(i));
        return item.widget ? item.widget->child(face)->data.text("text") : std::string("(none)");
    }
    menu::LiveWidget& rows() { return at({"Listing", "Scroll", "List"}); }
    menu::LiveWidget& players() { return at({"Room", "Players", "List"}); }
    bool clean() {
        for (const std::string& line : rt->log())
            if (line.find("script error") != std::string::npos || line.find("stopped:") != std::string::npos) {
                std::printf("  %s\n", line.c_str());
                return false;
            }
        return page.failure().empty();
    }
};

} // namespace

TEST(lobby_page_home) {
    Lobby l(home());
    CHECK(l.clean());
    CHECK(l.at({"Home"}).visible() && !l.at({"Room"}).visible() && !l.at({"Listing"}).visible());
    CHECK_EQ(l.focus(), std::string("Create"));
    CHECK_EQ(l.tip(), std::string("About Create"));
    CHECK_EQ(l.at({"Home", "Internet", "label"}).data.text("text"), std::string("Internet"));
    CHECK_EQ(l.at({"Home", "Internet", "info"}).data.text("text"), std::string("100%% it"));
    l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("home/0/press/0"));
    l.key(menu::Key::Down), l.key(menu::Key::Down);
    CHECK_EQ(l.focus(), std::string("Code"));
    l.key(menu::Key::Square); // the text alone
    CHECK_EQ(l.last(), std::string("home/2/other/0"));
    l.key(menu::Key::Right);
    CHECK(l.focus() == "Player" || l.focus() == "Server" || l.focus() == "Leave");
    l.key(menu::Key::Cancel);
    CHECK_EQ(l.last(), std::string("/0/back/0"));
    CHECK(l.clean());
}

TEST(lobby_page_list) {
    LobbyRows rows{row("Name", "Ann's"), choice("Wear", {"Off", "On"}, 0), choice("Boost", {"None", "Weak", "Strong"}, 1), row("More")};
    rows[3].enabled = false, rows[0].note = "Rename it.";
    Lobby l(list(1, rows));
    CHECK(l.clean());
    CHECK_EQ(l.focus(), std::string("List"));
    CHECK_EQ(l.rows().list_items.size(), size_t(4));
    CHECK_EQ(Lobby::cell(l.rows(), 1, "value"), std::string("Off"));
    CHECK_EQ(l.tip(), std::string("Rename it."));
    l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("rows/0/press/0"));
    l.key(menu::Key::Down);
    l.key(menu::Key::Accept); // one of two: the other
    CHECK_EQ(l.last(), std::string("rows/1/choose/1"));
    rows[1] = choice("Wear", {"Off", "On"}, 1);
    l.show(list(1, rows), 10); // the same list, changed: the cursor stays
    CHECK_EQ(Lobby::cell(l.rows(), 1, "value"), std::string("On"));
    CHECK(l.rows().data.number("focus_index") == 1);
    l.key(menu::Key::Right);
    CHECK_EQ(l.last(), std::string("rows/1/step/1"));
    l.key(menu::Key::Left);
    CHECK_EQ(l.last(), std::string("rows/1/step/-1"));
    // One of three: its choices, the one it has under the cursor.
    l.key(menu::Key::Down), l.key(menu::Key::Accept);
    CHECK(l.at({"Choice"}).visible());
    const size_t before = l.acts.size();
    l.key(menu::Key::Left); // nothing behind is reached
    CHECK_EQ(l.acts.size(), before);
    l.key(menu::Key::Down), l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("rows/2/choose/2"));
    CHECK(!l.at({"Choice"}).visible());
    CHECK_EQ(l.focus(), std::string("List"));
    l.key(menu::Key::Accept), l.key(menu::Key::Cancel); // closed without one
    CHECK(!l.at({"Choice"}).visible());
    CHECK_EQ(l.last(), std::string("rows/2/choose/2"));
    // A row that may not be chosen.
    l.key(menu::Key::Down), l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("rows/3/refused/0"));
    l.key(menu::Key::Cancel);
    CHECK_EQ(l.last(), std::string("/0/back/0"));
    CHECK(l.clean());
}

TEST(lobby_page_long_list_and_another) {
    LobbyRows cars;
    for (int i = 0; i < 1200; ++i) cars.push_back(row("Car " + std::to_string(i), std::to_string(i) + " HP"));
    Lobby l(list(1, cars, 700, false));
    l.run(60);
    CHECK(l.clean());
    CHECK_EQ(Lobby::cell(l.rows(), 700, "label"), std::string("Car 700"));
    int made = 0;
    for (const auto& item : l.rows().list_items) made += item.widget != nullptr;
    CHECK(made > 5 && made < 60); // the rows in sight alone
    l.key(menu::Key::R1, 60);
    CHECK_EQ(Lobby::cell(l.rows(), 709, "label"), std::string("Car 709"));
    l.show(list(2, {row("Alone")}), 20);
    CHECK_EQ(l.rows().list_items.size(), size_t(1));
    CHECK_EQ(Lobby::cell(l.rows(), 0, "label"), std::string("Alone"));
    l.show(list(2, {}), 20);
    CHECK(l.clean());
}

TEST(lobby_page_room) {
    Lobby l(room(32, true));
    CHECK(l.clean());
    CHECK(l.at({"Room"}).visible());
    CHECK_EQ(l.focus(), std::string("Course"));
    CHECK_EQ(l.tip(), std::string("Tip Course"));
    CHECK_EQ(l.players().list_items.size(), size_t(32));
    CHECK_EQ(Lobby::cell(l.players(), 31, "name"), std::string("Player 32"));
    CHECK(l.at({"Room", "Start"}).visible() && !l.at({"Room", "Ready"}).visible());
    l.key(menu::Key::Start);
    CHECK_EQ(l.last(), std::string("/0/start/0"));
    l.key(menu::Key::Select);
    CHECK_EQ(l.last(), std::string("/0/chat/0"));
    l.key(menu::Key::Right), l.key(menu::Key::Accept); // the laps
    CHECK(l.at({"Choice"}).visible());
    l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("commands/1/choose/1"));
    l.focus_on({"Room", "Players", "List"});
    l.key(menu::Key::Down), l.key(menu::Key::Accept), l.key(menu::Key::Down), l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("players/1/choose/1"));
    // Someone leaves and a message comes while the cursor is on the players.
    LobbyView fewer = room(3, true);
    fewer.list("chat", {row("Ann", "Hello"), row("Bob", "50% done")});
    l.show(fewer, 20);
    CHECK_EQ(l.players().list_items.size(), size_t(3));
    CHECK_EQ(Lobby::cell(l.at({"Room", "Log", "List"}), 1, "text"), std::string("50%% done"));
    CHECK_EQ(l.focus(), std::string("List"));
    // The quick messages.
    l.focus_on({"Room", "Quick"});
    l.key(menu::Key::Accept), l.key(menu::Key::Down), l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("quick/0/choose/1"));
    CHECK(l.clean());
}

TEST(lobby_page_guest_and_question) {
    Lobby l(room(2, false));
    CHECK(!l.at({"Room", "Start"}).visible() && l.at({"Room", "Ready"}).visible());
    l.key(menu::Key::Start);
    CHECK_EQ(l.last(), std::string("/0/ready/0"));
    l.focus_on({"Room", "Laps"});
    l.key(menu::Key::Accept); // the host's
    CHECK_EQ(l.last(), std::string("commands/1/refused/0"));
    LobbyView asks = room(2, false);
    asks.text["ask"] = "Leave this lobby?", asks.text["ask_yes"] = "Leave", asks.text["ask_no"] = "Stay";
    l.show(asks, 10);
    CHECK(l.at({"Ask"}).visible());
    CHECK_EQ(l.focus(), std::string("No"));
    l.key(menu::Key::Start); // (not behind it)
    CHECK_EQ(l.last(), std::string("commands/1/refused/0"));
    l.key(menu::Key::Left);
    CHECK_EQ(l.focus(), std::string("Yes"));
    l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("/0/answer/1"));
    l.key(menu::Key::Cancel);
    CHECK_EQ(l.last(), std::string("/0/answer/0"));
    l.focus_on({"Ask"}); // the pointer beside its box: the keys find it again
    l.key(menu::Key::Right);
    CHECK_EQ(l.focus(), std::string("No"));
    l.show(room(2, false), 10);
    CHECK(!l.at({"Ask"}).visible());
    CHECK_EQ(l.focus(), std::string("Laps"));
    LobbyView typing = room(2, false);
    typing.text["typing"] = "Chat", typing.text["typed"] = "Hel_", typing.text["message"] = "Bob left";
    l.show(typing, 10);
    CHECK(l.at({"Typing"}).visible() && l.at({"ToolTip", "Message"}).visible());
    CHECK(l.clean());
}

// From page to page, each opened again with the focus where it was; the end.
TEST(lobby_page_changes_and_leaves) {
    Lobby l(home());
    l.show(room(2, true));
    CHECK(l.at({"Room"}).visible() && !l.at({"Home"}).visible());
    l.focus_on({"Room", "Settings"});
    l.show(list(1, {row("One"), row("Two")}, 1));
    CHECK(l.at({"Listing"}).visible());
    CHECK_EQ(Lobby::cell(l.rows(), 1, "label"), std::string("Two"));
    l.show(room(2, true));
    CHECK_EQ(l.focus(), std::string("Settings"));
    LobbyView cards;
    cards.text["page"] = "view", cards.number["pages"] = 2;
    cards.list("cards", {row("You", "Zonda"), row("Bob", "Mini")});
    l.show(cards);
    CHECK(l.at({"Cards", "Card1"}).visible() && !l.at({"Cards", "Card2"}).visible());
    l.key(menu::Key::L1);
    CHECK_EQ(l.last(), std::string("/0/page/-1"));
    l.focus_on({"Cards", "Next"});
    l.key(menu::Key::Accept);
    CHECK_EQ(l.last(), std::string("/0/page/1"));
    CHECK(l.clean());
    LobbyView end;
    end.text["page"] = "exit";
    l.show(end, 200);
    CHECK(l.rt->finished());
}

TEST(lobby_page_without_pictures) {
    Lobby l(home(), [](const std::string&) { return std::optional<Bytes>(); });
    CHECK(!l.page.failure().empty());
}

// lobby.adc is lobby.ad's (tools/build-menu-projects.sh after a change).
TEST(lobby_page_script_is_compiled) {
    const std::string folder = std::string(GT4R_SOURCE_DIR) + "/src/gt4r/menu/projects/lobby/";
    const auto source = host::read_text(folder + "lobby.ad"), hash = host::read_text(folder + "lobby.sha256");
    CHECK(source && hash);
    std::string hex;
    for (u8 b : gt3r::sha256(ByteSpan(reinterpret_cast<const u8*>(source->data()), source->size()))) hex += "0123456789abcdef"[b >> 4], hex += "0123456789abcdef"[b & 15];
    CHECK(hash->substr(0, 64) == hex); // (else: tools/build-menu-projects.sh)
}
