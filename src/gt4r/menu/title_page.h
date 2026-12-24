#pragma once
// The title (arcade TopRoot) with what GT4 SpecII Revisited adds to it:
//   - Leaderboards under Gran Turismo Mode, which asks the app for the online leaderboard as the place on Gran Turismo mode's map
//     does (map_leaderboard.h), and Resume race over Arcade Mode while a suspended race is kept (Runtime::title_resume). Both are
//     rows of the page's own list: copies of its Arcade Mode row put into the script's `button_list`, which its onInitialize
//     builds the list from, so they look, fade and are found again as the disc's rows are. The list shows one row more;
//   - the subtitle "R-Spec" in the menus' own title font, in place of the disc's picture of Spec II's name.
// Nothing changes where the page is not as expected.

#include <memory>

namespace gt4r::menu {

class Runtime;
struct LiveWidget;

// The arcade project loaded, before its onLoad. `leaderboard`: the app has the online leaderboard's page.
void dress_title(Runtime& rt, LiveWidget& project, bool leaderboard);

// Around the title's onInitialize (nothing on any other page): Resume race in the list or not, then the first choice, which stays
// Arcade Mode.
void before_title_opens(Runtime& rt, LiveWidget& page);
void after_title_opened(Runtime& rt, LiveWidget& page);

// The suspended race is gone while the title is open: its row with it.
void drop_title_resume(Runtime& rt);

} // namespace gt4r::menu
