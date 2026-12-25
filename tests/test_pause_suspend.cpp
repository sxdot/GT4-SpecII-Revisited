// The pause menu's Suspend & Exit row (race/pause_suspend.h): on a made-up movie laid out as the discs' pause menu, and on
// the disc's own.

#include "test_framework.h"

#include "gt4r/base/app_words.h"
#include "gt4r/race/pause_suspend.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

using namespace gt4r;
using race::StrobeMovie;
using race::StrobePlayer;

namespace {

StrobeMovie::Track track(u16 kind, int first, int end, u16 index, u32 depth, float x, float y, const char* name = "") {
    StrobeMovie::Track t;
    t.kind = kind, t.first = first, t.end = end, t.index = index, t.depth = depth, t.name = name;
    StrobeMovie::Key k;
    k.x = x, k.y = y;
    t.keys = {k};
    return t;
}
StrobeMovie::Shape box(float x0, float y0, float x1, float y1) {
    StrobeMovie::Shape s;
    s.x0 = x0, s.y0 = y0, s.x1 = x1, s.y1 = y1;
    StrobeMovie::Shape::Group g;
    g.triangles = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y0}, {x1, y1}, {x0, y1}};
    s.groups = {g};
    return s;
}

// CONTINUE, EXIT and Screen Setting (MENU_NORMAL, frames 1 .. 4), with RETRY too (MENU_RETRY, 5 .. 8); each stops.
StrobeMovie pause_menu() {
    StrobeMovie m;
    m.fps = 30;
    m.shapes = {box(0, 0, 192, 104), box(0, 0, 192, 134), box(0, 0, 4, 4), box(-71, -10, 71, 10)};
    m.shapes[0].groups[0].triangles.push_back({0, 100}); // (a corner's notch, over the foot)
    m.actions = {Bytes{0x07, 0x00}, Bytes{0x06, 0x00}}; // stop, play
    m.sprites.resize(1);
    for (const char* words : {"CONTINUE", "EXIT", "Screen Setting", "RETRY"}) {
        StrobeMovie::TextField text;
        text.text = words;
        m.texts.push_back(text);
        StrobeMovie::Sprite state, row;
        state.tracks = {track(3, 0, 1, 3, 1, 0, 0), track(StrobeMovie::kText, 0, 1, u16(m.texts.size() - 1), 2, 0, 0)};
        m.sprites.push_back(state);
        const u16 s = u16(m.sprites.size() - 1);
        StrobeMovie::Button b;
        b.states = {s, s, s, s};
        b.conditions = {{u16(0x04), 1}}; // (pressed: the row's animation)
        m.buttons.push_back(b);
        row.frames = 3, row.frame_actions = {{0, 0}, {2, 0}};
        row.tracks = {track(StrobeMovie::kButton, 0, 1, u16(m.buttons.size() - 1), 1, 0, 0)};
        m.sprites.push_back(row);
    }
    StrobeMovie::Sprite& root = m.sprites[0];
    root.frames = 9, root.labels = {{1, "MENU_NORMAL"}, {5, "MENU_RETRY"}}, root.frame_actions = {{3, 0}, {7, 0}};
    const auto row = [](u16 i) { return u16(2 + 2 * i); };
    root.tracks = {track(3, 1, 5, 0, 1, 224, 178), track(3, 5, 9, 1, 1, 224, 178),
                   track(3, 1, 9, 2, 2, 224, 278),
                   track(StrobeMovie::kSprite, 2, 5, row(0), 3, 320, 198, "DEFAULT"), track(StrobeMovie::kSprite, 2, 5, row(1), 4, 320, 228),
                   track(StrobeMovie::kSprite, 2, 5, row(2), 5, 320, 258),
                   track(StrobeMovie::kSprite, 6, 9, row(0), 3, 320, 198, "DEFAULT"), track(StrobeMovie::kSprite, 6, 9, row(3), 4, 320, 228),
                   track(StrobeMovie::kSprite, 6, 9, row(1), 5, 320, 258), track(StrobeMovie::kSprite, 6, 9, row(2), 6, 320, 288)};
    StrobeMovie::Track& corner = root.tracks[2];
    corner.keys.assign(8, corner.keys[0]);
    for (size_t i = 4; i < 8; ++i) corner.keys[i].y = 308;
    return m;
}

// The words drawn, with their heights, top to bottom.
std::vector<std::pair<float, std::string>> words(const StrobePlayer& p) {
    std::vector<std::pair<float, std::string>> out;
    for (const StrobePlayer::Draw& d : p.draw_list())
        if (d.text) out.push_back({d.m[5], d.words});
    std::sort(out.begin(), out.end());
    return out;
}

void play(StrobePlayer& p, int frames) {
    for (int i = 0; i < frames; ++i) p.advance(1.0f / 30.0f);
}

} // namespace

TEST(pause_suspend_row_is_the_last_and_answers_suspend) {
    StrobeMovie m = pause_menu();
    CHECK(race::add_suspend_row(m, "Suspend & Exit"));
    auto movie = std::make_shared<const StrobeMovie>(m);
    std::string result;
    StrobePlayer p(movie, [&](const std::string& n, const std::vector<StrobePlayer::Value>& a) {
        if (n == "EXIT_MENU" && !a.empty()) result = a[0].to_string();
        return StrobePlayer::Value{};
    });
    play(p, 4);
    const auto rows = words(p);
    CHECK(rows.size() == 4);
    if (rows.size() != 4) return;
    CHECK(rows[1].second == "EXIT"); // (the disc's own row keeps its words)
    CHECK(rows[3].second == "Suspend & Exit");
    CHECK(std::fabs(rows[3].first - rows[2].first - 30) < 0.01f);
    p.key(0x26); // (up from CONTINUE: round to the last)
    p.key(0x20);
    play(p, 4);
    CHECK(result == race::kPauseSuspend);
}

TEST(pause_suspend_row_fits_longer_words) {
    for (const char* language : {"US", "ES", "FR", "IT", "DE"}) {
        StrobeMovie m = pause_menu();
        const std::string row = app_words(language).suspend_exit;
        m.fonts = {"hm_16#1*80,90"};
        m.texts[1].font = 0;
        CHECK(race::add_suspend_row(m, row));
        const StrobeMovie::TextField& text = m.texts.back();
        CHECK(text.text == row && (size_t(text.font) == 1) == (row.size() > 14));
        if (language == std::string("FR")) CHECK(m.fonts[1] == "hm_16#1*56,90"); // (narrower, no lower)
        CHECK(m.texts[1].font == 0 && m.fonts[0] == "hm_16#1*80,90");
    }
}

TEST(pause_suspend_row_makes_its_panels_taller) {
    StrobeMovie m = pause_menu();
    CHECK(race::add_suspend_row(m, "Suspend & Exit"));
    const std::vector<StrobeMovie::Track>& t = m.sprites[0].tracks;
    CHECK(m.shapes[t[0].index].y1 == 134 && m.shapes[t[1].index].y1 == 164);
    CHECK(m.shapes[t[0].index].groups[0].triangles.back().y == 130);
    CHECK(m.shapes[0].y1 == 104 && m.shapes[1].y1 == 134); // (other states' panels as they were)
    CHECK(t[2].key_at(1).y == 308 && t[2].key_at(4).y == 308 && t[2].key_at(5).y == 338 && t[2].key_at(8).y == 338);
}

TEST(pause_suspend_row_leaves_another_movie_alone) {
    StrobeMovie m = pause_menu();
    m.sprites[0].labels.pop_back();
    const size_t tracks = m.sprites[0].tracks.size(), sprites = m.sprites.size();
    CHECK(!race::add_suspend_row(m, "Suspend & Exit"));
    CHECK(m.sprites[0].tracks.size() == tracks && m.sprites.size() == sprites);
}

TEST(pause_suspend_row_on_the_discs_menu) {
    if (test::discs().empty()) SKIP("set GT4R_DISC");
    for (const auto& disc : test::discs()) {
        const gt3r::Volume::Entry* e = disc->volume().find("menu/common/pause.strb");
        if (!e) continue; // (Prologue's)
        StrobeMovie m = StrobeMovie::parse(disc->volume().read(*e));
        CHECK(race::add_suspend_row(m, "Suspend & Exit"));
        auto movie = std::make_shared<const StrobeMovie>(std::move(m));
        for (const bool retry : {false, true}) {
            std::string result;
            StrobePlayer p(movie, [&](const std::string& name, const std::vector<StrobePlayer::Value>& a) {
                std::string n = name;
                for (char& c : n) c = char(std::toupper(static_cast<unsigned char>(c)));
                if (n == "EXIT_MENU" && !a.empty()) result = a[0].to_string();
                if (n == "RETRYENABLE") return StrobePlayer::Value::number(retry ? 1 : 0);
                if (n == "SCREENSETTINGENABLE") return StrobePlayer::Value::number(1);
                return StrobePlayer::Value{};
            });
            play(p, 20);
            const auto rows = words(p);
            CHECK(!rows.empty() && rows.back().second == "Suspend & Exit");
            p.key(0x26);
            p.key(0x20);
            play(p, 30);
            CHECK(result == race::kPauseSuspend);
        }
    }
}
