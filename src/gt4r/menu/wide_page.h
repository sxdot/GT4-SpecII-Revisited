#pragma once

// The menus' pages on a picture wider than 4:3. A page is 640 x 480 in the middle of the picture; a wide page also uses what
// is beside it. Its root says so with `wide_page` (how many page units it may take on each side at most), and its widgets say
// how they follow with two properties of ours, in shares of that side:
//   wide_x   how far the widget moves to the right (-1: with the left edge, 1: with the right one)
//   wide_w   how much wider it gets (2 with wide_x -1: from edge to edge)
// The discs' own pages have none of them; Gran Turismo mode's map is given them here (its map is larger than its window).

#include "gt4r/menu/runtime.h"

namespace gt4r::menu {

// Lays `page` out for `side` page units beside it (0: 4:3), from however it is laid out now; what it took is left in the
// page's `wide_side` (the scripts read it too). Nothing for a page that is not a wide one.
void fit_wide(LiveWidget& page, float side);

// The side a page is laid out for (0: a 4:3 one).
inline float wide_side(const LiveWidget& page) { return page.data.number("wide_side"); }

} // namespace gt4r::menu
