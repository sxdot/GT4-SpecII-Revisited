#pragma once

// The body kits of the car shown on Gran Turismo mode's dealer page (gtmode's BuyCarRoot): cars whose kits are cars of their own
// (formats/db/mod_car_kits.h) stand on the dealer's strip once, and the page shows any of them in that place.
// app/screen_menu_viewer.cpp draws the choice over the page.

#include "gt4r/formats/db/mod_car_kits.h"

#include <optional>
#include <vector>

namespace gt4r::menu {

class Runtime;

struct DealerKits {
    std::vector<db::KitChoice> kits; // the car itself first
    int at = 0;                      // the one shown
};
// None unless the page is open on its strip of cars (not on the color or Buy steps, a used car, or with the page's texts hidden)
// at a car with kits.
std::optional<DealerKits> dealer_kits(Runtime& rt);
// The next (1) or the previous (-1) kit in the car's place, round at the ends. False when there is none.
bool change_dealer_kit(Runtime& rt, int by);

} // namespace gt4r::menu
