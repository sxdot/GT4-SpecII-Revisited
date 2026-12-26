// Liveries' paint chips (race/livery_chips.h): the colors a mod gives, and those worked out from a livery's pictures.

#include "test_framework.h"

#include "base/file.h"
#include "formats/png_writer.h"
#include "formats/texture_pack.h"
#include "gt4r/formats/db/specdb.h"
#include "gt4r/race/car_liveries.h"
#include "gt4r/race/car_spec.h"
#include "gt4r/race/livery_chips.h"
#include "race/custom_paints.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace gt4r;

namespace {
constexpr u32 rgb(u32 hex) { return (hex >> 16 & 0xFF) | (hex & 0xFF00) | (hex & 0xFF) << 16; } // as written, #RRGGBB
// `a` is the color `b` as the lit car shows it: up to half again as bright.
bool like(u32 a, u32 b) {
    const int top = std::max({int(b & 0xFF), int(b >> 8 & 0xFF), int(b >> 16 & 0xFF), 1});
    const float lift = std::max(1.0f, std::min(1.5f, 245.0f / float(top)));
    for (int k = 0; k < 24; k += 8)
        if (std::abs(int(a >> k & 0xFF) - int(float(b >> k & 0xFF) * lift)) > 12) return false;
    return true;
}
// A look of 1000 places: each color on that many of them.
std::vector<u32> look(const std::vector<std::pair<u32, int>>& parts) {
    std::vector<u32> out;
    for (const auto& [hex, n] : parts) out.insert(out.end(), size_t(n), rgb(hex));
    return out;
}
} // namespace

TEST(livery_chip_values) {
    CHECK((race::parse_chip("#1E3A8A, #FFFFFF") == std::vector<u32>{rgb(0x1E3A8A), 0xFFFFFFu}));
    CHECK((race::parse_chip("  #1e3a8a #FFFFFF,#000000 , #123456 #ABCDEF") == std::vector<u32>{rgb(0x1E3A8A), 0xFFFFFFu, 0, rgb(0x123456)}));
    CHECK((race::parse_chip("#1E3A8A ; the main one") == std::vector<u32>{rgb(0x1E3A8A)}));
    CHECK((race::parse_chip("#1E3A8A, #FFFFFF # two") == std::vector<u32>{rgb(0x1E3A8A), 0xFFFFFFu}));
    CHECK(race::parse_chip("").empty() && race::parse_chip("blue, white").empty() && race::parse_chip("#12345").empty());

    // The words: each color with its bit, the paint's metallic bit kept, its other flags and colors not.
    const std::array<u32, 4> under{0x07112233u, 0x01445566u, 0, 0};
    CHECK((race::colored_chip(under, {}) == under));
    CHECK((race::colored_chip(under, {0x0000FFu, 0xFF0000u, 0x00FF00u}) == std::array<u32, 4>{0x030000FFu, 0x01FF0000u, 0x0100FF00u, 0}));
    CHECK((race::colored_chip({0x01FFFFFFu, 0, 0, 0}, {0u}) == std::array<u32, 4>{0x01000000u, 0, 0, 0}));
}

TEST(livery_chip_colors_of_a_look) {
    const std::vector<float> even(1000, 1.0f);
    const auto of = [&](const std::vector<std::pair<u32, int>>& parts) { return race::look_colors({look(parts)}, even).front(); };
    std::vector<u32> c = of({{0x1E3A8A, 600}, {0xFFFFFF, 390}, {0xCC0000, 10}}); // (the last: a small mark)
    CHECK(c.size() == 2 && like(c[0], rgb(0x1E3A8A)) && like(c[1], 0xFFFFFFu));
    c = of({{0x050505, 930}, {0xCCBC29, 70}}); // black with gold lines
    CHECK(c.size() == 2 && like(c[0], rgb(0x050505)) && like(c[1], rgb(0xCCBC29)));
    c = of({{0x050505, 900}, {0xF0F0F0, 60}, {0xB80000, 40}}); // black with white and red marks: the red
    CHECK(c.size() == 2 && like(c[1], rgb(0xB80000)));
    c = of({{0x050505, 930}, {0xF0F0F0, 70}});
    CHECK(c.size() == 2 && like(c[1], 0xF0F0F0u));
    c = of({{0xC83D08, 700}, {0x681705, 300}}); // orange and its shadow
    CHECK(c.size() == 1 && like(c[0], rgb(0xC83D08)));
    c = of({{0xF5F5F5, 450}, {0x350058, 350}, {0xC0A03F, 200}});
    CHECK(c.size() == 3 && like(c[1], rgb(0x350058)) && like(c[2], rgb(0xC0A03F)));
    CHECK(race::look_colors({{}}, {}).front().empty());

    // The cabin, black in every livery, is not the car's color.
    const auto two = race::look_colors({look({{0x080808, 600}, {0x005978, 250}, {0xBC2908, 150}}), look({{0x080808, 600}, {0xE4C60A, 400}})}, even);
    CHECK(two.size() == 2 && two[0].size() == 2 && like(two[0][0], rgb(0x005978)) && like(two[0][1], rgb(0xBC2908)));
    CHECK(two[1].size() == 1 && like(two[1][0], rgb(0xE4C60A)));
    // A car black in all of them stays black.
    const auto black = race::look_colors({look({{0x080808, 1000}}), look({{0x080808, 950}, {0xE4C60A, 50}})}, even);
    CHECK(black[0].size() == 1 && like(black[0][0], rgb(0x080808)) && black[1].size() == 2);
}

// On a disc's car: a livery's own `chip`, one worked out from its picture, and the cache.
TEST(livery_chips_disc) {
    Disc* disc = nullptr;
    for (const auto& d : test::discs())
        if (d->info().game == Game::GT4 && !d->volume().list_dir("car/menu").empty() && !disc) disc = d.get();
    if (!disc) SKIP("no Gran Turismo 4 disc (GT4R_DISC)");
    gt3r::Volume* vol = &disc->volume();
    db::SpecDb db(
        [vol](const std::string& path) -> std::optional<Bytes> {
            const gt3r::Volume::Entry* e = vol->find(path);
            return e ? std::optional<Bytes>(vol->read(*e)) : std::nullopt;
        },
        [vol](const std::string& dir) { return vol->list_dir(dir); }, "american");
    if (db.prologue()) SKIP("no Gran Turismo 4 disc");
    std::string label;
    for (const db::CarEntry& c : db.cars())
        if (label.empty() && race::car_paints(db, c.label).size() >= 2) label = c.label;
    CHECK(!label.empty());
    const int n = int(race::car_paints(db, label).size());

    const std::filesystem::path root = std::filesystem::temp_directory_path() / "gt4r_test_livery_chips", mods = root / "mods";
    std::filesystem::remove_all(root);
    const auto livery = [&](const std::string& name, const std::string& chip) {
        const std::filesystem::path folder = mods / "team" / "liveries" / name;
        std::filesystem::create_directories(folder);
        const std::string ini = "[livery]\nname = " + name + "\nmodel = " + label + "\npaint = 0\n" + chip;
        CHECK(gt3r::write_host_file((folder / "livery.ini").string(), Bytes(ini.begin(), ini.end())));
        std::vector<u32> px(64 * 64, 0xFF000000u | rgb(0x0040C0));
        for (size_t i = 0; i < px.size() / 4; ++i) px[i] = 0xFF000000u | rgb(0xFFD000);
        CHECK(gt3r::write_host_file((folder / "body-0123456789abcdef.png").string(), gt3r::encode_png(64, 64, px)));
    };
    livery("a_given", "chip = #112233, #FFFFFF\n");
    livery("b_worked_out", "");
    livery("c_bad", "chip = blue\n");
    gt3r::Vfs vfs(vol);
    vfs.scan_mods(mods.string(), nullptr);
    const std::shared_ptr<gt3r::race::CustomPaints> liveries = race::load_car_liveries(db, vfs);
    CHECK(liveries->size() == 3 && liveries->errors().empty());
    const std::string cache = (root / "chips.txt").string();
    for (int run = 0; run < 2; ++run) { // (the second from the cache)
        const race::LiveryChips chips(db, *liveries, vfs, cache);
        CHECK((chips.of(label, n) == std::vector<u32>{rgb(0x112233), 0xFFFFFFu}));
        for (int k = 1; k < 3; ++k) {
            const std::vector<u32> c = chips.of(label, n + k);
            CHECK(c.size() == 2 && like(c[0], rgb(0x0040C0)) && like(c[1], rgb(0xFFD000)));
        }
        CHECK(chips.of(label, 0).empty() && chips.of(label, n + 3).empty() && chips.of("no_such_car", 0).empty());
        CHECK(chips.errors().size() == 1);
        CHECK(gt3r::host_path_exists(cache));
    }
    race::set_livery_chips(nullptr);
    CHECK(race::livery_chip(label, n).empty());
    std::filesystem::remove_all(root);
}
