#pragma once

// The paint chips of liveries: a livery's own colors in the swatch the game's lists show for it, as the game's chips of two
// or more colors show a paint's. They are what a mod gives (`chip = #1E3A8A, #FFFFFF` in the livery's livery.ini; for one of
// a mod car's [paints], `<paint name> = #..., #...` in [chips] of the mod's mod.ini), else worked out from the pictures the
// livery puts on the body. Only the swatch: what the car is painted is race/car_liveries.h's.

#include "gt4r/base/types.h"

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gt3r {
class Vfs;
namespace race {
class CustomPaints;
}
} // namespace gt3r

namespace gt4r::db {
class SpecDb;
}

namespace gt4r::race {

// A `chip` value: one to four #RRGGBB, with commas or spaces between, the main color first; what follows the last (a comment)
// is left out. As bytes R, G, B. Empty when it does not start with a color.
std::vector<u32> parse_chip(std::string_view value);
// A chip's words (car_spec.h paint_chip) in these colors, with the gloss of the chip `under` (its metallic bit); `under` itself
// when there are none.
std::array<u32, 4> colored_chip(const std::array<u32, 4>& under, const std::vector<u32>& colors);

// The one to three colors each look of a car is known by. `looks`: the car in each livery, as the colors (bytes R, G, B) of the
// same places of its body; `weight`: how much each place counts. Places dark and alike in every look (the cabin, vents and
// shadows that share the body's picture) are not counted; small marks and shades of a color already taken are passed over.
std::vector<std::vector<u32>> look_colors(const std::vector<std::vector<u32>>& looks, const std::vector<float>& weight);

// The chips of the enabled mods' liveries. Those to work out are on a thread of its own, a car at a time, and kept in
// `cache_file` ("": nowhere) until one of the car's files changes; asking for a car's that is not done yet waits for it.
class LiveryChips {
public:
    LiveryChips(db::SpecDb& db, const gt3r::race::CustomPaints& paints, const gt3r::Vfs& vfs, std::string cache_file = {});
    ~LiveryChips();
    LiveryChips(const LiveryChips&) = delete;
    LiveryChips& operator=(const LiveryChips&) = delete;

    // The colors of a car's paint choice (race::car_paint's `pick`); empty: the chip of its paint.
    std::vector<u32> of(const std::string& label, int pick) const;
    // The problems found in the mods' values.
    const std::vector<std::string>& errors() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The app's (null: none, every chip its paint's), and a choice's colors from it. The menus' and the race's thread only.
void set_livery_chips(std::shared_ptr<const LiveryChips> chips);
std::vector<u32> livery_chip(const std::string& label, int pick);

} // namespace gt4r::race
