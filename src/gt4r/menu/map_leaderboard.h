#pragma once
// The online leaderboard's place on Gran Turismo mode's map (gtmode TopRoot), among the game's own: between the License Center and
// the Beginner Events, where the map and the grid its keys go by are free. Its icon is the disc's race/trophy.mdl, the gold emblem of
// a passed license test, turning while it has the focus as the others do. Chosen, it asks the app for the leaderboard
// (Runtime::take_leaderboard_asked), which covers the map.

namespace gt4r::menu {

class Runtime;
struct LiveWidget;

// Added to the gtmode project's widgets before their onLoad. Nothing when the map is not as expected or has no emblem.
void add_map_leaderboard(Runtime& rt, LiveWidget& project);

} // namespace gt4r::menu
