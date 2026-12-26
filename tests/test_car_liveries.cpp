// Liveries on the discs' cars (race/car_liveries.h): a mod's livery folder names a car by its label and one of its
// paints; its pictures, keyed by the car's textures in that paint, go over the body when the car wears it.

#include "test_framework.h"

#include "base/file.h"
#include "formats/model/gtm1.h"
#include "formats/png_writer.h"
#include "formats/texture_pack.h"
#include "gt4r/formats/db/specdb.h"
#include "gt4r/formats/model/car_model.h"
#include "gt4r/formats/model/mdls.h"
#include "gt4r/race/car_liveries.h"
#include "gt4r/race/car_spec.h"
#include "gt4r/race/replay_file.h"
#include "gt4r/save/memory_card.h"
#include "gt4r/settings/texture_files.h"
#include "race/custom_paints.h"
#include "base/config.h"
#include "vfs/vfs.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <filesystem>
#include <map>
#include <string>

using namespace gt4r;

TEST(car_livery_on_disc_car) {
    if (test::discs().empty()) SKIP("set GT4R_DISC");
    Disc* disc = nullptr;
    for (const auto& d : test::discs())
        if (d->info().game == Game::GT4 && !d->volume().list_dir("car/menu").empty() && !disc) disc = d.get();
    if (!disc) SKIP("no Gran Turismo 4 disc");
    gt3r::Volume* vol = &disc->volume();
    const settings::FileReader read = [vol](const std::string& path) -> std::optional<Bytes> {
        const gt3r::Volume::Entry* e = vol->find(path);
        return e ? std::optional<Bytes>(vol->read(*e)) : std::nullopt;
    };
    db::SpecDb db(read, [vol](const std::string& dir) { return vol->list_dir(dir); }, "american");
    if (db.prologue()) SKIP("no Gran Turismo 4 disc"); // (Prologue's cars: Gran Turismo 3's layout)

    // A car with a race model, a showroom model and two paints or more.
    std::string label, model;
    std::vector<u32> paints;
    for (const db::CarEntry& c : db.cars()) {
        paints = race::car_paints(db, c.label);
        if (paints.size() < 2) continue;
        const std::optional<Bytes> lod = read("car/lod/" + c.model), menu = read("car/menu/" + c.model);
        if (!lod || !menu || !car::CarFile::is_car(*lod) || !car::CarFile::is_car(*menu)) continue;
        label = c.label, model = c.model;
        break;
    }
    CHECK(!label.empty());
    if (label.empty()) return;

    // The key of each model's largest body texture in the car's first paint, as the texture dump names it: the race
    // model and the showroom model have textures of their own, so a livery has pictures for both.
    const std::vector<std::string> files = {"car/lod/" + model, "car/menu/" + model};
    char part[16];
    std::snprintf(part, sizeof part, "/paint%02u", paints[0]);
    std::vector<u64> keys;
    for (const std::string& path : files) {
        const std::optional<Bytes> file = read(path);
        u64 key = 0;
        size_t biggest = 0;
        settings::for_each_texture(path, *file, read, [&](const std::string& name, const gt3r::texture_pack::FileTexture& t) {
            if (name != path + part || !t.texture) return;
            const size_t size = size_t(t.texture->width) * t.texture->height;
            if (size > biggest) biggest = size, key = t.key;
        });
        CHECK(key != 0);
        keys.push_back(key);
        std::printf("  %s (%s, %zu paints), paint %u: body texture %s\n", label.c_str(), path.c_str(), paints.size(), paints[0],
                    gt3r::texture_pack::key_name(key).c_str());
    }

    const std::filesystem::path mods = std::filesystem::temp_directory_path() / "gt4r_test_car_liveries" / "mods";
    std::filesystem::remove_all(mods);
    const std::filesystem::path folder = mods / "team" / "liveries" / "stripes";
    std::filesystem::create_directories(folder);
    const std::string ini = "[livery]\nname = Stripes\nmodel = " + label + "\npaint = 0\n";
    CHECK(gt3r::write_host_file((folder / "livery.ini").string(), Bytes(ini.begin(), ini.end())));
    for (u64 key : keys)
        CHECK(gt3r::write_host_file((folder / ("body-" + gt3r::texture_pack::key_name(key) + ".png")).string(),
                                    gt3r::encode_png(8, 8, std::vector<u32>(64, 0xFFFF00FFu))));
    const std::string alone = "[livery]\nmodel = " + label + "\ncolor = #102030\n"; // (a colour: after the livery, by name)
    CHECK(gt3r::write_host_file((mods / "team" / "liveries" / "x_colour.ini").string(), Bytes(alone.begin(), alone.end())));

    gt3r::Vfs vfs(vol);
    vfs.scan_mods(mods.string(), nullptr);
    std::shared_ptr<gt3r::race::CustomPaints> liveries = race::load_car_liveries(db, vfs);
    CHECK(liveries->size() == 2 && liveries->errors().empty());
    CHECK(liveries->disc_count(label) == int(paints.size()));
    gt3r::race::set_custom_paints(liveries);

    // The choice past the car's paints is the livery, on its paint, then the colour; past those, the car's paints again.
    const race::CarPaint worn = race::car_paint(db, label, u32(paints.size()));
    CHECK(worn.livery && !worn.computed && worn.paint == paints[0] && worn.index == 0);
    const race::CarPaint plain = race::car_paint(db, label, 1);
    CHECK(!plain.livery && !plain.computed && plain.paint == paints[1] && plain.index == 1);
    const race::CarPaint colour = race::car_paint(db, label, u32(paints.size() + 1));
    CHECK(!colour.livery && colour.computed && colour.computed->rgb == 0x302010u && colour.computed->finish == colour.index);
    const race::CarPaint past = race::car_paint(db, label, u32(paints.size() + 2));
    CHECK(!past.livery && !past.computed && past.index == int((paints.size() + 2) % paints.size()));

    // Each body decoded in that paint with the livery: the picture covers the texture it is keyed by.
    for (const std::string& path : files) {
        if (!worn.livery) break;
        const std::optional<Bytes> file = read(path);
        const car::CarFile c = car::CarFile::parse(*file);
        std::optional<Bytes> beside;
        ByteSpan pat = c.body_paint && c.body_paint < file->size() ? ByteSpan(*file).subspan(c.body_paint)
                                                                    : ((beside = read(path + ".pat")) ? ByteSpan(*beside) : ByteSpan{});
        const Bytes painted = car::painted_file(*file, pat, worn.paint);
        const ByteSpan body = ByteSpan(painted).subspan(c.body);
        mdls::Scene sc;
        sc.resolve_callbacks = true;
        mdls::Converted converted(body, sc);
        gt3r::gtm1::Options o;
        o.livery = worn.livery.get();
        const gt3r::scene::Model m = converted.build(o, label);
        size_t covered = 0;
        for (const gt3r::scene::Texture& t : m.textures)
            if (t.livery_cover) ++covered;
        CHECK(covered >= 1);
    }
    gt3r::race::set_custom_paints(nullptr);
    std::filesystem::remove_all(mods.parent_path());
}

namespace {

// Two liveries and a colour on "car7", of three paints, and no other car's.
std::shared_ptr<gt3r::race::CustomPaints> made_up_liveries(const std::vector<std::string>& ids) {
    auto out = std::make_shared<gt3r::race::CustomPaints>();
    out->add_model("car7", {0x0000FFu, 0x00FF00u, 0xFF0000u});
    for (const std::string& id : ids) {
        gt3r::race::CustomPaint p;
        p.model = "car7", p.name = id, p.file = "made up";
        if (id[0] == '#') p.rgb = 0x8A3A1Eu, p.finish = 1;
        else p.colour = false, p.finish = 2, p.id = id, p.pictures = std::make_shared<gt3r::texture_pack::Pack>();
        std::string err;
        CHECK(out->add(std::move(p), &err));
    }
    return out;
}

save::Codes car_codes() {
    return {[](u32 table, const std::string& label) -> u64 { return table == 0 && label.rfind("car", 0) == 0 ? u64(std::stoul(label.substr(3))) : ~u64(0); },
            [](u64 code) -> std::string { return (code >> 32) == 0 ? "car" + std::to_string(u32(code)) : std::string(); }};
}

} // namespace

// A livery's name outlives its number: mods added before it move the number, and a mod taken out leaves the car its paint.
TEST(car_livery_names) {
    gt3r::race::set_custom_paints(made_up_liveries({"team/a", "team/b", "#colour"}));
    CHECK(race::livery_id("car7", 1).empty() && race::own_paint("car7", 1) == 1);
    const std::string b = race::livery_id("car7", 4), colour = race::livery_id("car7", 5);
    CHECK(race::livery_id("car7", 3) == "team/a" && b == "team/b" && colour == "#1E3A8A@1");
    CHECK(race::own_paint("car7", 4) == 2 && race::own_paint("car7", 5) == 1);
    CHECK(race::livery_id("car8", 4).empty() && race::own_paint("car8", 4) == 4);
    CHECK(race::worn_pick("car7", 2, b) == 4 && race::worn_pick("car7", 1, colour) == 5 && race::worn_pick("car7", 1, "") == 1);
    gt3r::race::set_custom_paints(made_up_liveries({"aaa/new", "#colour", "team/b"}));
    CHECK(race::worn_pick("car7", 2, b) == 5 && race::worn_pick("car7", 1, colour) == 4);
    CHECK(race::livery_pick("car7", "team/a") == -1 && race::worn_pick("car7", 2, "team/a") == 2);
    gt3r::race::set_custom_paints(nullptr);
    CHECK(race::worn_pick("car7", 2, b) == 2 && race::worn_pick("car7", 1, colour) == 1 && race::worn_pick("car7", 1, "#junk") == 1);
}

// The garage's liveries beside the save: given back with the game, whether or not their mods are here; not to another car,
// another paint or another game; the save's own files are those of the car in its paint.
TEST(car_livery_saved) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "gt4r-save-test-liveries";
    fs::remove_all(dir);
    const auto car = [](const std::string& label, int paint, const std::string& livery) {
        menu::GarageEntry e;
        e.car = label, e.used = true, e.paint = paint, e.livery = livery;
        e.record.emplace();
        for (int s = 0; s < 3; ++s) e.record->sheet(s)[0x18] = u8(paint);
        return e;
    };
    menu::GameState s;
    s.username = "Driver", s.money = 1000;
    s.garage = {car("car3", 1, ""), car("car7", 2, "team/b with a space"), car("car7", 1, "#1E3A8A@1")};
    save::GameSave card(dir.string(), car_codes());
    CHECK(card.save_new(s, "Game Data") == save::Result::Ok);
    fs::path file;
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().extension() == ".modliveries") file = e.path();
    CHECK(!file.empty());
    const auto load = [&](menu::GameState& t) { return save::GameSave(dir.string(), car_codes()).load(t) == save::Result::Ok && t.garage.size() >= 3; };
    menu::GameState t;
    CHECK(load(t));
    if (t.garage.size() < 3 || file.empty()) return;
    CHECK(t.garage[0].livery.empty() && t.garage[1].livery == "team/b with a space" && t.garage[2].livery == "#1E3A8A@1");
    CHECK(t.garage[1].car == "car7" && t.garage[1].paint == 2 && t.garage[2].paint == 1);
    // Saved again with no mod of theirs: still theirs.
    gt3r::race::set_custom_paints(nullptr);
    CHECK(save::GameSave(dir.string(), car_codes()).save(t) == save::Result::Ok);
    menu::GameState again;
    CHECK(load(again) && again.garage[1].livery == "team/b with a space");
    // The file's lines for another car, another paint, no car, and junk: none taken, the game loaded all the same.
    const auto rewrite = [&](const std::string& from, const std::string& to) {
        std::string text;
        if (const std::optional<Bytes> b = gt3r::read_host_file(file.string())) text.assign(b->begin(), b->end());
        const size_t at = text.find(from);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) text.replace(at, from.size(), to);
        CHECK(gt3r::write_host_file(file.string(), Bytes(text.begin(), text.end())));
    };
    rewrite("1 0000000000000007 2 ", "1 0000000000000003 2 ");
    rewrite("2 0000000000000007 1 ", "junk\n999999 0000000000000007 1 x\n2 0000000000000007 5 ");
    menu::GameState u;
    CHECK(load(u) && u.garage[1].livery.empty() && u.garage[2].livery.empty() && u.garage[2].car == "car7" && u.garage[2].paint == 1);
    rewrite("key ", "key 1");
    CHECK(load(u) && u.garage[2].livery.empty());
    // No liveries: no file.
    CHECK(save::GameSave(dir.string(), car_codes()).save(u) == save::Result::Ok && !fs::exists(file));
    fs::remove_all(dir);
}

// A replay names its cars' liveries beside their paints; without any the file is as it was.
TEST(car_livery_in_replay) {
    race::ReplayFile f;
    f.course = "tsukuba", f.sequence = "single_race";
    f.cars = {{"car7", 2}, {"car3", 0}};
    f.other.emplace_back(race::ReplayFile::kWorldRecord, Bytes{1, 2, 3, 4});
    const Bytes plain = f.encode();
    f.cars[0].livery = "team/b";
    const Bytes b = f.encode();
    CHECK(b.size() > plain.size());
    const race::ReplayFile g = race::ReplayFile::decode(b);
    CHECK(g.cars.size() == 2 && g.cars[0].paint == 2 && g.cars[0].livery == "team/b" && g.cars[1].livery.empty());
    CHECK(g.world_record() && *g.world_record() == (Bytes{1, 2, 3, 4}));
    CHECK(race::ReplayFile::decode(plain).encode() == plain);
}

// A colour of a mod's: the paint it takes the finish of, its majority colour made the new one in the paint file.
TEST(car_colour_computed_disc) {
    if (test::discs().empty()) SKIP("set GT4R_DISC");
    Disc* disc = nullptr;
    for (const auto& d : test::discs())
        if (d->info().game == Game::GT4 && !d->volume().list_dir("car/menu").empty() && !disc) disc = d.get();
    if (!disc) SKIP("no Gran Turismo 4 disc");
    gt3r::Volume* vol = &disc->volume();
    const settings::FileReader read = [vol](const std::string& path) -> std::optional<Bytes> {
        const gt3r::Volume::Entry* e = vol->find(path);
        return e ? std::optional<Bytes>(vol->read(*e)) : std::nullopt;
    };
    db::SpecDb db(read, [vol](const std::string& dir) { return vol->list_dir(dir); }, "american");
    if (db.prologue()) SKIP("no Gran Turismo 4 disc");
    const auto pat_of = [&](const std::string& path, std::optional<Bytes>& file, std::optional<Bytes>& side) -> ByteSpan {
        file = read(path);
        if (!file || !car::CarFile::is_car(*file)) return {};
        const car::CarFile c = car::CarFile::parse(*file);
        if (c.body_paint && c.body_paint < file->size()) return ByteSpan(*file).subspan(c.body_paint);
        side = read(path + ".pat");
        return side ? ByteSpan(*side) : ByteSpan{};
    };
    // A car whose first paint is one colour, and one with a paint of two (its chip's second colour has a kind).
    std::string single, multi;
    u32 multi_paint = 0;
    for (const db::CarEntry& c : db.cars()) {
        const std::vector<u32> paints = race::car_paints(db, c.label);
        if (paints.size() < 3) continue;
        std::optional<Bytes> f, side;
        if (car::paint_count(pat_of("car/lod/" + c.model, f, side)) < paints.size()) continue;
        if (single.empty() && (race::paint_chip(db, c.label, paints[0])[1] >> 24) == 0) single = c.label;
        for (size_t i = 0; i < paints.size() && multi.empty(); ++i)
            if ((race::paint_chip(db, c.label, paints[i])[1] >> 24) != 0) multi = c.label, multi_paint = u32(i);
        if (!single.empty() && !multi.empty()) break;
    }
    CHECK(!single.empty() && !multi.empty());
    if (single.empty() || multi.empty()) return;

    const std::filesystem::path mods = std::filesystem::temp_directory_path() / "gt4r_test_car_colours" / "mods";
    std::filesystem::remove_all(mods);
    std::filesystem::create_directories(mods / "team" / "liveries");
    const std::string green = "[livery]\nname = Green\nmodel = " + single + "\ncolor = #10C020\nfinish = 0\n";
    const std::string two = "[livery]\nname = Green top\nmodel = " + multi + "\ncolor = #10C020\nfinish = " + std::to_string(multi_paint) + "\n";
    CHECK(gt3r::write_host_file((mods / "team" / "liveries" / "green.ini").string(), Bytes(green.begin(), green.end())));
    CHECK(gt3r::write_host_file((mods / "team" / "liveries" / "two.ini").string(), Bytes(two.begin(), two.end())));
    gt3r::Vfs vfs(vol);
    vfs.scan_mods(mods.string(), nullptr);
    gt3r::race::set_custom_paints(race::load_car_liveries(db, vfs));

    // The palette colours a paint file's paint `paint` writes, by their place in the file.
    const auto words = [](ByteSpan pat, u32 paint) {
        std::map<size_t, u32> out;
        const u32 patches = u32(pat[0x12]) | u32(pat[0x13]) << 8;
        const auto rd = [&](size_t o) { return u32(pat[o]) | u32(pat[o + 1]) << 8 | u32(pat[o + 2]) << 16 | u32(pat[o + 3]) << 24; };
        for (u32 k = 0; k < patches; ++k) {
            const size_t at = rd(0x20 + 4 * (size_t(paint) * patches + k));
            const u32 target = rd(at), bytes = rd(at + 4);
            for (u32 j = (4 - target % 4) % 4; j + 4 <= bytes; j += 4) out[at + 8 + j] = rd(at + 8 + j);
        }
        return out;
    };
    for (const std::string& label : {single, multi}) {
        const std::vector<u32> paints = race::car_paints(db, label);
        const race::CarPaint cp = race::car_paint(db, label, u32(paints.size()));
        CHECK(cp.computed && !cp.livery);
        if (!cp.computed) continue;
        CHECK(cp.computed->finish == (label == single ? 0 : int(multi_paint)) && cp.paint == paints[size_t(cp.computed->finish)]);
        CHECK(cp.computed->finish_colours.size() == (label == single ? 1u : 2u) || (label == multi && cp.computed->finish_colours.size() > 2));
        const db::CarEntry* e = nullptr;
        const std::vector<db::CarEntry> cars = db.cars();
        for (const db::CarEntry& c : cars)
            if (c.label == label) e = &c;
        std::optional<Bytes> f, side;
        const ByteSpan pat = pat_of("car/lod/" + e->model, f, side);
        const Bytes recoloured = race::computed_pat(pat, *cp.computed);
        CHECK(recoloured.size() == pat.size());
        // Only the finish paint's colours change; the changed ones lean to green, the rest of a two-colour paint stays.
        const std::map<size_t, u32> before = words(pat, cp.paint), after = words(recoloured, cp.paint);
        size_t changed = 0, kept = 0, outside = 0;
        double sum[3] = {0, 0, 0};
        std::set<size_t> mine; // the bytes of the finish paint's patches
        {
            const u32 patches = u32(pat[0x12]) | u32(pat[0x13]) << 8;
            const auto rd = [&](size_t o) { return u32(pat[o]) | u32(pat[o + 1]) << 8 | u32(pat[o + 2]) << 16 | u32(pat[o + 3]) << 24; };
            for (u32 k = 0; k < patches; ++k) {
                const size_t at = rd(0x20 + 4 * (size_t(cp.paint) * patches + k));
                for (u32 j = 0; j < rd(at + 4); ++j) mine.insert(at + 8 + j);
            }
        }
        for (size_t i = 0; i < pat.size(); ++i)
            if (pat[i] != recoloured[i] && !mine.count(i)) ++outside;
        for (const auto& [at, w] : before) {
            const u32 n = after.at(at);
            if ((n & 0xFFFFFFu) == (w & 0xFFFFFFu)) {
                ++kept;
                continue;
            }
            CHECK((n >> 24) == (w >> 24));
            ++changed;
            for (int k = 0; k < 3; ++k) sum[k] += double((n >> (8 * k)) & 0xFF);
        }
        std::printf("  %s (%zu paints) paint %u: %zu colours changed, %zu kept (green %.0f, red %.0f, blue %.0f)\n", label.c_str(), paints.size(), cp.paint, changed, kept,
                    changed ? sum[1] / double(changed) : 0.0, changed ? sum[0] / double(changed) : 0.0, changed ? sum[2] / double(changed) : 0.0);
        CHECK(changed > 0 && outside == 0);
        CHECK(sum[1] > sum[0] && sum[1] > sum[2]);
        if (label == multi) CHECK(kept > 0);
        // The body built in it.
        const car::CarFile c = car::CarFile::parse(*f);
        const Bytes painted = c.painted(*f, recoloured, cp.paint);
        CHECK(painted != car::painted_file(*f, pat, cp.paint));
    }
    gt3r::race::set_custom_paints(nullptr);
    std::filesystem::remove_all(mods.parent_path());
}

// The dealer's color page lists a car's liveries after the paints it shows; a car whose last paint the car table hides
// (GENERIC_CAR +0x12 bit 2) has its liveries one place sooner there than in its paint choices.
TEST(car_livery_arcade_places_disc) {
    if (test::discs().empty()) SKIP("set GT4R_DISC");
    Disc* disc = nullptr;
    for (const auto& d : test::discs())
        if (d->info().game == Game::GT4 && !d->volume().list_dir("car/menu").empty() && !disc) disc = d.get();
    if (!disc) SKIP("no Gran Turismo 4 disc");
    gt3r::Volume* vol = &disc->volume();
    const settings::FileReader read = [vol](const std::string& path) -> std::optional<Bytes> {
        const gt3r::Volume::Entry* e = vol->find(path);
        return e ? std::optional<Bytes>(vol->read(*e)) : std::nullopt;
    };
    db::SpecDb db(read, [vol](const std::string& dir) { return vol->list_dir(dir); }, "american");
    if (db.prologue()) SKIP("no Gran Turismo 4 disc");

    // A car that hides a paint, with a race model in its first paint.
    std::string label, path;
    std::vector<u32> paints;
    for (const db::CarEntry& c : db.cars()) {
        paints = race::car_paints(db, c.label);
        if (paints.size() < 2 || race::paints_shown(db, c.label) != int(paints.size()) - 1) continue;
        const std::optional<Bytes> lod = read("car/lod/" + c.model);
        if (!lod || !car::CarFile::is_car(*lod)) continue;
        label = c.label, path = "car/lod/" + c.model;
        break;
    }
    CHECK(!label.empty());
    if (label.empty()) return;
    char part[16];
    std::snprintf(part, sizeof part, "/paint%02u", paints[0]);
    u64 key = 0;
    settings::for_each_texture(path, *read(path), read, [&](const std::string& name, const gt3r::texture_pack::FileTexture& t) {
        if (name == path + part && t.texture && !key) key = t.key;
    });
    CHECK(key != 0);
    std::printf("  %s: %zu paints, %d shown\n", label.c_str(), paints.size(), race::paints_shown(db, label));

    const std::filesystem::path mods = std::filesystem::temp_directory_path() / "gt4r_test_car_livery_places" / "mods";
    std::filesystem::remove_all(mods);
    const std::filesystem::path folder = mods / "team" / "liveries" / "stripes";
    std::filesystem::create_directories(folder);
    const std::string ini = "[livery]\nname = Stripes\nmodel = " + label + "\npaint = 0\n";
    CHECK(gt3r::write_host_file((folder / "livery.ini").string(), Bytes(ini.begin(), ini.end())));
    CHECK(gt3r::write_host_file((folder / ("body-" + gt3r::texture_pack::key_name(key) + ".png")).string(),
                                gt3r::encode_png(8, 8, std::vector<u32>(64, 0xFFFF00FFu))));
    gt3r::Vfs vfs(vol);
    vfs.scan_mods(mods.string(), nullptr);
    gt3r::race::set_custom_paints(race::load_car_liveries(db, vfs));

    const int n = int(paints.size()), shown = n - 1;
    CHECK(race::listed_liveries(db, label).size() == 1);
    CHECK(race::pick_of_place(db, label, 0) == 0 && race::place_of_pick(db, label, 0) == 0);
    CHECK(race::pick_of_place(db, label, shown) == n); // the livery
    CHECK(race::place_of_pick(db, label, n) == shown);
    CHECK(race::car_paint(db, label, u32(race::pick_of_place(db, label, shown))).livery != nullptr);
    gt3r::race::set_custom_paints(nullptr);
    CHECK(race::listed_liveries(db, label).empty() && race::pick_of_place(db, label, shown) == shown);
    std::filesystem::remove_all(mods.parent_path());
}
