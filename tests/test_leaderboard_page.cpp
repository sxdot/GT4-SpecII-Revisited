// The online leaderboard's page on the game's menus (menu/leaderboard_page.h): our own project, run without a disc by a reader that
// gives it empty picture packs. How it looks is checked with a disc (docs/PLAYING.md, --screen leaderboard).

#include "test_framework.h"

#include "base/sha256.h"
#include "gt4r/menu/leaderboard_page.h"
#include "gt4r/menu/runtime_internal.h"
#include "gt4r/save/host_files.h"

#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace gt4r;
using menu::LeaderboardPage;
using Page = LeaderboardPage;
using Row = LeaderboardPage::Row;
using script::Value;

namespace {

// A picture pack with nothing in it, for the disc's.
std::optional<Bytes> empty_packs(const std::string& path) {
    if (path.size() < 4 || path.substr(path.size() - 4) != ".gpb") return std::nullopt;
    Bytes pack(16, 0);
    std::memcpy(pack.data(), "gpb1", 4);
    return pack;
}

Row row(const char* course, const char* player, const char* car, u32 ms, u8 tune, u8 car_class, u8 drivetrain, u16 rank, u32 set_at) {
    Row r;
    r.course = course, r.course_name = std::string(course) + " circuit", r.player = player, r.car_name = car, r.time_ms = ms;
    r.tune = tune, r.tuned = tune != 0, r.car = std::string("code_") + car, r.car_class = car_class, r.drivetrain = drivetrain, r.rank = rank, r.set_at = set_at;
    return r;
}
std::vector<Row> three() {
    return {row("tsukuba", "Ann", "Zonda", 60000, 1, 2, 3, 1, 300), row("tsukuba", "me", "Alpine", 61500, 0, 0, 4, 2, 500),
            row("tsukuba", "Cid", "Mini", 70001, 6, 0, 1, 3, 400)};
}

struct Board {
    LeaderboardPage page;
    std::unique_ptr<menu::Runtime> rt;
    int asked = 0;
    std::string course;
    LeaderboardPage::Filter filter;

    explicit Board(menu::FileReader files = empty_packs) {
        page.player = "Me", page.named = true;
        page.set_tracks({{"tsukuba", "Tsukuba"}, {"apricot", "Apricot Hill"}});
        page.cars_wanted = [] { return std::vector<Page::Car>{{"b2", "Beta Two", "Beta"}, {"a1", "Alfa One", "Alfa"}, {"b1", "Beta One", "Beta"}, {"x", "Kit", ""}}; };
        page.on_ask = [this](const std::string& c, const LeaderboardPage::Filter& f) { ++asked, course = c, filter = f; };
        rt = std::make_unique<menu::Runtime>(LeaderboardPage::reader(std::move(files)));
        rt->boot();
        page.install(*rt);
        rt->start_project(LeaderboardPage::kProject);
        run(5);
    }
    void run(int frames) {
        for (int i = 0; i < frames; ++i) rt->update();
    }
    void key(menu::Key k, int frames = 90) { rt->key(k), run(frames); }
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
    int rows() { return int(at({"Scroll", "List"}).list_items.size()); }
    std::string text(int i, const char* face) {
        const auto& item = at({"Scroll", "List"}).list_items.at(size_t(i));
        return item.widget ? item.widget->child(face)->data.text("text") : std::string();
    }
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

TEST(leaderboard_page_script_is_compiled) {
    const std::string at = std::string(GT4R_SOURCE_DIR) + "/src/gt4r/menu/projects/leaderboard/leaderboard";
    const std::optional<std::string> source = host::read_text(at + ".ad"), stamp = host::read_text(at + ".sha256");
    CHECK(source && stamp);
    std::string hex;
    for (u8 b : gt3r::sha256(ByteSpan(reinterpret_cast<const u8*>(source->data()), source->size()))) hex += "0123456789abcdef"[b >> 4], hex += "0123456789abcdef"[b & 15];
    CHECK(stamp->substr(0, 64) == hex); // (else: tools/build-menu-projects.sh)
}

TEST(leaderboard_page_lists_tracks_then_a_tracks_times) {
    Board b;
    CHECK(b.clean() && b.asked == 1 && b.course.empty() && b.filter == LeaderboardPage::Filter{});
    CHECK(b.at({"Message"}).visible() && b.rows() == 0);
    b.page.show(Page::State::Ready, {row("apricot", "100%", "Zonda", 60000, 1, 2, 3, 1, 300), row("tsukuba", "me", "Alpine", 61500, 0, 0, 4, 1, 500)});
    b.run(5);
    CHECK(b.clean() && b.rows() == 2 && !b.at({"Message"}).visible() && b.focus() == "List");
    CHECK(b.text(0, "title") == "apricot circuit" && b.text(0, "time") == "1'00.000" && b.text(0, "kind") == "MR  GT500");
    CHECK(b.text(0, "detail") == "100%%  /  Zonda"); // ('%' begins the texts' markup)
    CHECK(b.text(0, "tag") == "Tuned" && b.text(1, "tag") == "You");
    // The second track opened: its times asked for; Triangle: the tracks again, at its row.
    b.key(menu::Key::Down);
    b.key(menu::Key::Accept);
    CHECK(b.clean() && b.asked == 2 && b.course == "tsukuba");
    b.page.show(Page::State::Ready, three());
    b.run(5);
    CHECK(b.rows() == 3 && b.text(2, "rank") == "3" && b.text(2, "title") == "Cid");
    b.key(menu::Key::Cancel);
    CHECK(b.asked == 3 && b.course.empty() && !b.rt->finished());
    b.page.show(Page::State::Ready, {row("apricot", "a", "Zonda", 60000, 1, 2, 3, 1, 300), row("tsukuba", "me", "Alpine", 61500, 0, 0, 4, 1, 500)});
    b.run(5);
    CHECK(b.at({"Scroll", "List"}).data.number("focus_index") == 1);
    // And from there out.
    b.key(menu::Key::Cancel, 120);
    CHECK(b.clean() && b.rt->finished());
}

TEST(leaderboard_page_filters) {
    Board b;
    b.page.show(Page::State::Ready, three());
    b.run(5);
    // Car class: its menu opened, one down, chosen.
    b.focus_on({"Class"});
    b.key(menu::Key::Accept, 30), b.key(menu::Key::Down, 30), b.key(menu::Key::Accept, 30);
    CHECK(b.clean() && b.asked == 2 && b.filter.car_class == 1 && b.filter.drivetrain == 0);
    // Car: a maker, then one of its cars (makers and cars by name, those of no maker last).
    b.page.show(Page::State::Ready, three());
    b.run(5);
    b.focus_on({"Car"});
    b.key(menu::Key::Accept, 10);
    CHECK(b.rows() == 4 && b.text(0, "title") == "All cars" && b.text(1, "title") == "Alfa" && b.text(2, "title") == "Beta" && b.text(3, "title") == "Others");
    b.key(menu::Key::Down, 5), b.key(menu::Key::Down, 5), b.key(menu::Key::Accept, 10);
    CHECK(b.rows() == 2 && b.text(0, "title") == "Beta One" && b.text(1, "title") == "Beta Two");
    // (Triangle goes a step back)
    b.key(menu::Key::Cancel, 10);
    CHECK(b.rows() == 4 && b.asked == 2);
    b.key(menu::Key::Down, 5), b.key(menu::Key::Down, 5), b.key(menu::Key::Accept, 10), b.key(menu::Key::Accept, 10);
    CHECK(b.clean() && b.asked == 3 && b.filter.car == "b1" && b.filter.car_class == 1);
    CHECK(b.at({"Car", "label"}).data.text("text") == "Beta One");
    // Track: by name, every track first.
    b.focus_on({"Track"});
    b.key(menu::Key::Accept, 10);
    CHECK(b.rows() == 3 && b.text(0, "title") == "All tracks" && b.text(1, "title") == "Apricot Hill");
    b.key(menu::Key::Down, 5), b.key(menu::Key::Accept);
    CHECK(b.clean() && b.asked == 4 && b.course == "apricot" && b.filter.car == "b1");
}

TEST(leaderboard_page_sorts) {
    Board b;
    b.page.show(Page::State::Ready, three());
    b.run(5);
    const auto players = [&] {
        std::string out;
        for (int i = 0; i < 3; ++i) out += b.page.row(i)->player + " ";
        return out;
    };
    const char* const kOrders[] = {"Ann me Cid ", "Ann me Cid ", "Ann Cid me ", "me Cid Ann ", "Ann me Cid ", "Cid Ann me ", "me Ann Cid ", "me Cid Ann "};
    script::Vm& vm = b.rt->vm();
    const Value board = vm.lookup("main::leaderboard");
    for (int order = 0; order < 8; ++order) {
        const Value arg = Value::integer(order);
        vm.call(vm.attribute(board, "sort"), script::Args(&arg, 1));
        CHECK(players() == kOrders[order]);
    }
}

TEST(leaderboard_page_without_times) {
    // Not reached: Try again asks once more.
    Board b;
    b.page.show(Page::State::Failed);
    b.run(5);
    CHECK(b.clean() && b.at({"Retry"}).visible() && b.focus() == "Retry");
    b.key(menu::Key::Accept, 10);
    CHECK(b.asked == 2 && !b.at({"Retry"}).visible());
    b.page.show(Page::State::Ready);
    b.run(5);
    CHECK(b.clean() && b.at({"Message", "text"}).data.text("text") == "No times yet");
    // An older directory answered a filter it does not know: its rows are not passed off as the filter's.
    b.focus_on({"Drive"});
    b.key(menu::Key::Accept, 30), b.key(menu::Key::Down, 30), b.key(menu::Key::Accept, 30);
    CHECK(b.filter.drivetrain == 1);
    b.page.show(Page::State::Ready, three(), false);
    b.run(5);
    CHECK(b.clean() && b.rows() == 0 && b.at({"Message"}).visible());
}

TEST(leaderboard_page_tells_when_it_cannot_be_shown) {
    Board b([](const std::string&) -> std::optional<Bytes> { return std::nullopt; });
    CHECK(!b.page.failure().empty());
}

TEST(leaderboard_page_texts) {
    CHECK(Page::has_times("gymkhana") && Page::has_times("testcourse") && Page::has_times("tt_suzuka") && Page::has_times("fisco"));
    CHECK(!Page::has_times("ss_shibuya") && !Page::has_times("gymkhana_maze") && !Page::has_times("testcourse_100m") && !Page::has_times("lasvegas") && !Page::has_times(""));
    CHECK(Page::lap_time(60000) == "1'00.000" && Page::lap_time(754321) == "12'34.321");
    CHECK(Page::plain("50% of 100%") == "50%% of 100%%");
    CHECK(Page::tuning(0) == "As sold" && Page::tuning(7) == "Setup changed, upgraded parts, other tires" && Page::tuning(2) == "Upgraded parts");
}
