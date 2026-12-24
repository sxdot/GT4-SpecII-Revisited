#include "gt4r/menu/leaderboard_page.h"

#include "gt4r/menu/native.h"

#include "base/config.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <iterator>
#include <numeric>
#include <set>
#include <string_view>
#include <utility>

namespace gt4r::menu_projects { // (CMakeLists.txt embeds them)
extern const unsigned char kLeaderboardLayout[];
extern const std::size_t kLeaderboardLayout_size;
extern const unsigned char kLeaderboardScript[];
extern const std::size_t kLeaderboardScript_size;
} // namespace gt4r::menu_projects

namespace gt4r::menu {

namespace {

using script::Args;
using script::Value;
using script::Vm;

constexpr const char* kNoMaker = "Others";

bool name_less(const std::string& a, const std::string& b) {
    const std::string x = gt3r::to_lower(a), y = gt3r::to_lower(b);
    return x != y ? x < y : a < b;
}

std::string date(u32 when) {
    static const char* const kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (!when) return {};
    const std::time_t t = std::time_t(when);
    std::tm day{};
#if defined(_WIN32)
    if (localtime_s(&day, &t) != 0) return {};
#else
    if (!localtime_r(&t, &day)) return {};
#endif
    return std::string(kMonths[day.tm_mon]) + " " + std::to_string(day.tm_mday) + ", " + std::to_string(day.tm_year + 1900);
}

} // namespace

FileReader LeaderboardPage::reader(FileReader disc) {
    return [disc = std::move(disc)](const std::string& path) -> std::optional<Bytes> {
        namespace files = menu_projects;
        const std::string_view name = !path.empty() && path[0] == '/' ? std::string_view(path).substr(1) : std::string_view(path);
        if (name == "projects/leaderboard/leaderboard.mproject") return Bytes(files::kLeaderboardLayout, files::kLeaderboardLayout + files::kLeaderboardLayout_size);
        if (name == "projects/leaderboard/leaderboard.adc") return Bytes(files::kLeaderboardScript, files::kLeaderboardScript + files::kLeaderboardScript_size);
        return disc ? disc(path) : std::nullopt;
    };
}

std::string LeaderboardPage::plain(std::string text) {
    for (size_t i = 0; (i = text.find('%', i)) != std::string::npos; i += 2) text.insert(i, 1, '%');
    return text;
}

std::string LeaderboardPage::lap_time(u32 ms) {
    char text[24];
    std::snprintf(text, sizeof text, "%u'%02u.%03u", ms / 60000, ms / 1000 % 60, ms % 1000);
    return text;
}

std::string LeaderboardPage::tuning(u8 bits) {
    std::string out;
    for (const auto& [bit, what] : {std::pair<u8, const char*>{net::kTuneSetup, "setup changed"}, {net::kTuneParts, "upgraded parts"}, {net::kTuneTires, "other tires"}})
        if (bits & bit) out += (out.empty() ? "" : ", ") + std::string(what);
    if (out.empty()) return "As sold";
    out[0] = char(out[0] - 'a' + 'A');
    return out;
}

void LeaderboardPage::show(State state, std::vector<Row> rows, bool detailed) {
    state_ = state, rows_ = std::move(rows), detailed_ = detailed;
    order_.resize(rows_.size());
    std::iota(order_.begin(), order_.end(), size_t(0));
    ++serial_;
}

const LeaderboardPage::Row* LeaderboardPage::row(int i) const { return i >= 0 && size_t(i) < order_.size() ? &rows_[order_[size_t(i)]] : nullptr; }

// The website's columns to sort by; rows alike by their time.
void LeaderboardPage::sort(int order) {
    std::iota(order_.begin(), order_.end(), size_t(0));
    if (order <= 0) return;
    // (what a row lacks goes last)
    const auto number = [](u32 n) { return n ? n : 0xFFFFFFFFu; };
    std::stable_sort(order_.begin(), order_.end(), [&](size_t x, size_t y) {
        const Row &a = rows_[x], &b = rows_[y];
        int by = 0;
        const auto text = [](const std::string& p, const std::string& q) { return name_less(p, q) ? -1 : name_less(q, p) ? 1 : 0; };
        const auto count = [](u32 p, u32 q) { return p < q ? -1 : p > q ? 1 : 0; };
        switch (order) {
        case 2: by = text(a.player, b.player); break;
        case 3: by = text(a.car_name, b.car_name); break;
        case 4: by = count(number(a.car_class), number(b.car_class)); break;
        case 5: by = count(number(a.drivetrain), number(b.drivetrain)); break;
        case 6: by = count(detailed_ ? a.tune : a.tuned, detailed_ ? b.tune : b.tuned); break;
        case 7: by = -count(a.set_at, b.set_at); break;
        default: break; // (1: by time)
        }
        return by ? by < 0 : a.time_ms < b.time_ms;
    });
}

bool LeaderboardPage::has_times(std::string_view course) {
    for (std::string_view other : {"ss_", "gymkhana_", "testcourse_"})
        if (course.substr(0, other.size()) == other) return false;
    return !course.empty() && course != "fisco_slalom" && course != "lasvegas";
}

void LeaderboardPage::set_tracks(std::vector<Track> tracks) {
    std::stable_sort(tracks.begin(), tracks.end(), [](const Track& a, const Track& b) { return name_less(a.name, b.name); });
    tracks_ = std::move(tracks);
}

void LeaderboardPage::set_cars(std::vector<Car> cars) {
    for (Car& c : cars)
        if (c.maker.empty()) c.maker = kNoMaker;
    std::stable_sort(cars.begin(), cars.end(), [](const Car& a, const Car& b) { return name_less(a.name, b.name); });
    cars_ = std::move(cars);
    std::set<std::string> makers;
    for (const Car& c : cars_) makers.insert(c.maker);
    makers_.assign(makers.begin(), makers.end());
    std::stable_sort(makers_.begin(), makers_.end(), [](const std::string& a, const std::string& b) {
        const bool x = a == kNoMaker, y = b == kNoMaker;
        return x != y ? y : name_less(a, b);
    });
}

// The picker's rows: every track or maker, "all" the first; or the cars of the maker in row `of`.
void LeaderboardPage::pick(int what, int of) {
    if (what != kPickTrack && cars_.empty() && cars_wanted) set_cars(cars_wanted());
    offered_.clear(), picking_ = what;
    if (what == kPickTrack) {
        offered_.push_back({"", "All tracks"});
        offered_.insert(offered_.end(), tracks_.begin(), tracks_.end());
    } else if (what == kPickMaker) {
        offered_.push_back({"", "All cars"});
        for (const std::string& m : makers_) offered_.push_back({"", m});
    } else if (of > 0 && size_t(of) <= makers_.size()) {
        for (const Car& c : cars_)
            if (c.maker == makers_[size_t(of) - 1]) offered_.push_back({c.label, c.name});
    }
}

std::string LeaderboardPage::summary() const {
    if (state_ != State::Ready || rows_.empty() || (filter_.needs_details() && !detailed_)) return {};
    const std::string n = std::to_string(rows_.size());
    if (!course_.empty()) return "Top " + n + (rows_.size() == 1 ? " time" : " times");
    return n + (rows_.size() == 1 ? " track" : " tracks");
}

// What the website tells on hovering a row, and how far the row is from its list's fastest.
std::string LeaderboardPage::note(int i) const {
    const Row* r = row(i);
    if (!r) return {};
    if (course_.empty()) return "See the 20 fastest laps of this track.";
    std::string out = detailed_ ? tuning(r->tune) : r->tuned ? "Tuned" : "As sold";
    u32 best = r->time_ms;
    for (const Row& other : rows_) best = std::min(best, other.time_ms);
    if (r->time_ms > best) {
        char gap[32];
        std::snprintf(gap, sizeof gap, "   +%u.%03u s", (r->time_ms - best) / 1000, (r->time_ms - best) % 1000);
        out += gap;
    }
    if (detailed_) out += filter_.car.empty() ? "   Choose it for this car's times." : "   Choose it for every car again.";
    return out;
}

void LeaderboardPage::install(Runtime& rt) {
    auto board = std::make_shared<Object>("Leaderboard");
    board->property("state", [this] { return Value::integer(int(state_)); });
    board->property("serial", [this] { return Value::integer(serial_); });
    board->property("count", [this] { return Value::integer(s32(rows_.size())); });
    board->property("detailed", [this] { return Value::integer(detailed_); });
    // (an older directory answered: its times are of every class, drivetrain and car)
    board->property("lacks_filter", [this] { return Value::integer(state_ == State::Ready && !detailed_ && filter_.needs_details()); });
    board->property("summary", [this] { return Value::string(summary()); });
    board->property("named", [this] { return Value::integer(named); });
    board->property("player_name", [this] { return Value::string(plain(player)); });
    board->property("pick_count", [this] { return Value::integer(s32(offered_.size())); });
    board->method("ask", [this](Vm&, const Value&, Args a) {
        course_ = arg_text(a, 0);
        filter_.tune = net::BoardQuery::Tune(std::clamp(arg_int(a, 1), 0, 2));
        filter_.car_class = u8(std::clamp(arg_int(a, 2), 0, int(std::size(net::BoardQuery::kClasses)) - 1));
        filter_.drivetrain = u8(std::clamp(arg_int(a, 3), 0, int(std::size(net::BoardQuery::kDrivetrains)) - 1));
        filter_.car = arg_text(a, 4);
        show(State::Asking);
        if (on_ask) on_ask(course_, filter_);
        return Value{};
    });
    const auto text = [&](const char* name, std::function<std::string(const Row&)> of) {
        board->method(name, [this, of](Vm&, const Value&, Args a) {
            const Row* r = row(arg_int(a, 0));
            return Value::string(r ? of(*r) : std::string());
        });
    };
    text("getCourse", [](const Row& r) { return r.course; });
    text("getCourseName", [](const Row& r) { return plain(r.course_name); });
    text("getPlayer", [](const Row& r) { return plain(r.player); });
    text("getCar", [](const Row& r) { return plain(r.car_name); });
    text("getCarCode", [](const Row& r) { return r.car; });
    text("getTime", [](const Row& r) { return lap_time(r.time_ms); });
    text("getDate", [](const Row& r) { return date(r.set_at); });
    text("getKind", [](const Row& r) {
        const std::string drive = net::BoardQuery::kDrivetrains[r.drivetrain], kind = net::BoardQuery::kClasses[r.car_class];
        return drive + (drive.empty() || kind.empty() ? "" : "  ") + kind;
    });
    text("getTag", [this](const Row& r) {
        const bool mine = named && gt3r::to_lower(r.player) == gt3r::to_lower(player);
        return std::string(mine ? r.tuned ? "You, tuned" : "You" : r.tuned ? "Tuned" : "");
    });
    // Its place on the track, whatever the order and the filters (an older directory's rows: their order).
    board->method("getPlace", [this](Vm&, const Value&, Args a) {
        const Row* r = row(arg_int(a, 0));
        return Value::integer(!r ? 0 : r->rank ? r->rank : s32(r - rows_.data()) + 1);
    });
    board->method("getNote", [this](Vm&, const Value&, Args a) { return Value::string(note(arg_int(a, 0, -1))); });
    board->method("sort", [this](Vm&, const Value&, Args a) { return sort(arg_int(a, 0)), Value{}; });
    board->method("pick", [this](Vm&, const Value&, Args a) { return pick(arg_int(a, 0), arg_int(a, 1)), Value{}; });
    board->method("pickName", [this](Vm&, const Value&, Args a) {
        const int i = arg_int(a, 0, -1);
        return Value::string(i >= 0 && size_t(i) < offered_.size() ? plain(offered_[size_t(i)].name) : std::string());
    });
    board->method("pickCode", [this](Vm&, const Value&, Args a) {
        const int i = arg_int(a, 0, -1);
        return Value::string(i >= 0 && size_t(i) < offered_.size() ? offered_[size_t(i)].label : std::string());
    });
    // The row of the track or car chosen now (its maker's among the makers).
    board->method("pickIndex", [this](Vm&, const Value&, Args a) {
        const std::string code = arg_text(a, 0);
        if (picking_ == kPickMaker) {
            for (const Car& c : cars_)
                if (c.label == code) return Value::integer(s32(std::find(makers_.begin(), makers_.end(), c.maker) - makers_.begin()) + 1);
            return Value::integer(0);
        }
        for (size_t i = 0; i < offered_.size(); ++i)
            if (offered_[i].label == code) return Value::integer(s32(i));
        return Value::integer(0);
    });
    board->method("openWeb", [this](Vm&, const Value&, Args) {
        if (on_web) on_web();
        return Value{};
    });
    board->method("fail", [this](Vm&, const Value&, Args a) {
        failure_ = arg_text(a, 0, "the page could not start");
        return Value{};
    });
    rt.vm().root()->define("leaderboard", object_value(board));
}

} // namespace gt4r::menu
