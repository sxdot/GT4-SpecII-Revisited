// Mod cars that are one car with body kits (formats/db/mod_car_kits.h): one place at the dealer, whose page chooses the kit.

#include "menu_run_flow.h"

#include "gt4r/formats/db/mod_car_kits.h"
#include "gt4r/menu/dealer_kits.h"
#include "gt4r/menu/game_internal.h"

#include "base/file.h"

#include <filesystem>
#include <memory>

namespace {

db::ModCarDef def(const std::string& label, const std::string& name, u16 year, const std::string& maker = "Volkswagen") {
    db::ModCarDef d;
    d.label = label, d.name = name, d.maker = maker, d.year = year;
    return d;
}

db::KitGroups groups(const std::vector<db::ModCarDef>& cars) {
    std::vector<const db::ModCarDef*> p;
    for (const db::ModCarDef& d : cars) p.push_back(&d);
    return db::kit_groups(p, [](const std::string& label) { return label == "disc_car"; });
}

} // namespace

TEST(mod_car_kit_groups) {
    using Kits = std::vector<db::KitChoice>;
    std::vector<db::ModCarDef> cars = {
        def("corrado_race", "Corrado VR6 IE Race Kit FH1 '95", 1995), def("corrado_c", "Corrado VR6 IE Kit C FH1 '95", 1995),
        def("corrado", "Corrado VR6 IE FH1 '95", 1995),               def("corrado_b", "Corrado VR6 IE Kit B FH1 '95", 1995),
        def("other", "Corrado VR6 '95", 1995),                        def("f40_race", "F40 Race Kit '87", 1987, "Ferrari"),
        def("syclone", "Syclone '91", 1991, "GMC"),                   def("syclone_white", "Syclone White Kit '91", 1991, "gmc"),
        def("syclone_92", "Syclone Gray Kit '91", 1992, "GMC"),       def("kitty", "Kitten '95", 1995),
    };
    db::KitGroups g = groups(cars);
    CHECK(g.size() == 2);
    CHECK((g["corrado"] == Kits{{"corrado", "Stock"}, {"corrado_b", "Kit B"}, {"corrado_c", "Kit C"}, {"corrado_race", "Race Kit"}}));
    CHECK((g["syclone"] == Kits{{"syclone", "Stock"}, {"syclone_white", "White Kit"}})); // (the other year's is no kit of it)

    // The car's file says: another name, none, a disc's car, a car that is not there, and files that name each other.
    cars[1].kit_of = "none";
    cars[3].kit = "Wide body";
    cars[4].kit_of = "corrado_b"; // (a kit's kit: the car's)
    cars[2].kit = "Standard";
    cars[5].kit_of = "disc_car", cars[5].kit = "LM";
    cars[7].kit_of = "no_such_car";
    cars[8].kit_of = "kitty", cars[9].kit_of = "syclone_92";
    g = groups(cars);
    CHECK(g.size() == 2);
    CHECK((g["corrado"] == Kits{{"corrado", "Standard"}, {"other", "Corrado VR6 '95"}, {"corrado_race", "Race Kit"}, {"corrado_b", "Wide body"}}));
    CHECK((g["disc_car"] == Kits{{"disc_car", "Stock"}, {"f40_race", "LM"}}));

    // Not for sale, or the car itself gone: no group.
    cars[2].for_sale = false, cars[4].kit_of.clear(), cars[5].for_sale = false;
    CHECK(groups(cars).empty());

    std::string err;
    const std::optional<db::ModCarDef> d =
        db::parse_mod_car("[car]\nlabel = a_b\nname = A B\ndonor = c\n[dealer]\nkit_of = Corrado\nkit = Kit Z\n", &err);
    CHECK(d && d->kit_of == "corrado" && d->kit == "Kit Z");
}

// At a dealer: the car once, its kits in its place, the kit shown bought; a kit whose car is taken out stands alone.
TEST(disc_mod_car_kits_at_the_dealer) {
    Disc* disc = nullptr;
    for (const auto& d : test::discs())
        if (d->info().game == Game::GT4 && !d->volume().list_dir("car/menu").empty() && !disc) disc = d.get();
    if (!disc) SKIP("set GT4R_DISC to a Gran Turismo 4 disc");
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "gt4r_test_mod_car_kits" / "cars";
    std::filesystem::create_directories(dir);
    const auto car = [&](const std::string& label, const std::string& name, int price) {
        const std::string text = "[car]\nlabel = " + label + "\nname = " + name + "\nmaker = Alfa Romeo\nyear = 2026\nprice = " + std::to_string(price) +
                                 "\ndonor = _147_20_twinspark_02\n";
        const std::string path = (dir / (label + ".ini")).string();
        gt3r::write_host_file(path, Bytes(text.begin(), text.end()));
        return "test_mod\t" + path + "\n";
    };
    const std::string base = car("gt4r_kits_26", "Kit Test `26", 20000);
    const std::string kits = car("gt4r_kits_b_26", "Kit Test Kit B `26", 21000) + car("gt4r_kits_race_26", "Kit Test Race Kit `26", 22000);
    auto list = std::make_shared<std::string>(kits + base);
    Flow f(*disc, "US", {}, true, {}, {}, [disc, list](const std::string& path) -> std::optional<Bytes> {
        if (path == "mods/.cars") return Bytes(list->begin(), list->end());
        const gt3r::Volume::Entry* e = disc->volume().find(path);
        return e ? std::optional<Bytes>(disc->volume().read(*e)) : std::nullopt;
    });
    menu::GameState& game = f.rt->game();
    game.card.has_game_data = true, game.username = "Player", game.money = 500000;
    f.rt->boot();
    f.rt->start_project(f.rt->first_project());
    f.rt->settle();
    if (f.page() == "MovieRoot") f.press({menu::Key::Start});
    CHECK(f.rt->finished() && f.rt->advance());
    f.rt->settle();
    f.press({menu::Key::Down, menu::Key::Accept});
    CHECK(f.rt->finished() && f.rt->wanted_project() == "gtmode" && f.rt->advance());
    f.rt->settle();
    f.rt->set_focus(*f.rt->current_page(), f.rt->current_page()->child("ScrollWindow")->child("clip")->child("space")->child("DealerItaly"));
    f.press({menu::Key::Accept});
    const auto listed = [&](const std::string& label) {
        const script::Value v = f.rt->vm().lookup("GTmodeProject::NewCarData::alfaromeo_carlist");
        const std::vector<script::Value>* items = v.items();
        return items && std::any_of(items->begin(), items->end(), [&](const script::Value& x) { return x.as_string() == label; });
    };
    CHECK(listed("gt4r_kits_26") && !listed("gt4r_kits_b_26") && !listed("gt4r_kits_race_26"));
    const size_t count = f.rt->vm().lookup("GTmodeProject::NewCarData::alfaromeo_carlist").items()->size();
    CHECK(f.rt->vm().lookup("GTmodeProject::NewCarData::alfaromeo_carnum").i == s32(count));
    f.press({menu::Key::Accept, menu::Key::Accept});
    CHECK(f.page() == "BuyCarRoot" && f.focus() == "CarItem");
    CHECK(!menu::dealer_kits(*f.rt) && !menu::change_dealer_kit(*f.rt, 1)); // (the disc's first car)
    for (size_t i = 0; i + 1 < count; ++i) f.press({menu::Key::Right});
    std::optional<menu::DealerKits> k = menu::dealer_kits(*f.rt);
    CHECK(k && k->at == 0 && k->kits.size() == 3 && k->kits[1].name == "Kit B" && k->kits[2].name == "Race Kit");
    const auto shown = [&] { return f.rt->vm().lookup("GTmodeProject::BuyCarRoot::current_car").as_string(); };
    CHECK(shown() == "gt4r_kits_26");
    CHECK(menu::change_dealer_kit(*f.rt, -1));
    f.rt->settle();
    CHECK(shown() == "gt4r_kits_race_26" && menu::dealer_kits(*f.rt) && menu::dealer_kits(*f.rt)->at == 2);
    CHECK(menu::change_dealer_kit(*f.rt, 1) && menu::change_dealer_kit(*f.rt, 1));
    f.rt->settle();
    CHECK(shown() == "gt4r_kits_b_26");
    CHECK(listed("gt4r_kits_26") && !listed("gt4r_kits_b_26")); // (the dealer's own list as it was)
    f.press({menu::Key::Accept});
    CHECK(f.focus() == "ColItem" && !menu::dealer_kits(*f.rt)); // (the colors: no kits)
    f.press({menu::Key::Accept, menu::Key::Accept, menu::Key::Right, menu::Key::Accept});
    CHECK(f.page() == "GetCarRoot" && game.garage.size() == 1 && !game.garage.empty() && game.garage[0].car == "gt4r_kits_b_26");
    f.press({menu::Key::Accept});
    CHECK(game.money == 500000 - 21000);
    CHECK(f.clean());

    *list = kits; // the car's own mod off
    menu::refresh_mod_cars(*f.rt);
    CHECK(!listed("gt4r_kits_26") && listed("gt4r_kits_b_26") && listed("gt4r_kits_race_26"));
    *list = kits + base;
    menu::refresh_mod_cars(*f.rt);
    CHECK(listed("gt4r_kits_26") && !listed("gt4r_kits_b_26") && !listed("gt4r_kits_race_26"));
    CHECK(f.clean());
    std::filesystem::remove_all(dir.parent_path());
}
