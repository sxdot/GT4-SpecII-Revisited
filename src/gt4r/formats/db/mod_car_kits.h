#pragma once

// Mod cars that are one car with different body kits. Each kit is a car file of its own (its body, wheels and figures its own),
// so without this each stands at the dealer as a car. Here they are put together: the dealer lists the car once, and its page
// chooses the kit (menu/dealer_kits.h). A bought kit is that kit's car, as it always was: saves know nothing of the groups.

#include "gt4r/formats/db/mod_cars.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace gt4r::db {

struct KitChoice {
    std::string label; // the car
    std::string name;  // "Stock", "Kit B", "Race Kit"
    bool operator==(const KitChoice&) const = default;
};
// By the label of the car the dealer lists: its choices, itself first, then its kits by name ("Race Kit" and others after the
// lettered ones). Only cars with a kit.
using KitGroups = std::map<std::string, std::vector<KitChoice>>;

// The groups of these cars. A car is a kit of another when its file says so ([dealer] kit_of = <label>; `kit` its name on the
// page), or when its name less "Kit <letter or number>" or "<word> Kit" is the name of another of the cars, of the same maker and
// year ("Corrado VR6 IE Kit B FH1 '95" of "Corrado VR6 IE FH1 '95"); kit_of = none keeps a car on its own. Cars not for sale are
// in no group. `known`: whether the game has a car (kit_of may name one of the disc's).
KitGroups kit_groups(const std::vector<const ModCarDef*>& cars, const std::function<bool(const std::string&)>& known);

} // namespace gt4r::db
