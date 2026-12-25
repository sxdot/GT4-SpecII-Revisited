// The menus' pages on a picture wider than 4:3 (menu/wide_page.h): widgets that follow the sides, laid out again for another
// shape and back; copies and list rows; Gran Turismo mode's map. Layouts made up here.

#include "test_framework.h"

#include "gt4r/menu/lobby_page.h"
#include "gt4r/menu/runtime.h"
#include "gt4r/menu/runtime_internal.h"
#include "gt4r/menu/transform.h"
#include "gt4r/menu/wide_page.h"

#include <cmath>
#include <string>

using namespace gt4r;

namespace {

menu::FileReader no_files() {
    return [](const std::string&) -> std::optional<Bytes> { return std::nullopt; };
}
bool is(const menu::LiveWidget& w, float x, float width) {
    const menu::Rect r = w.data.rect("geometry").value_or(menu::Rect{});
    return std::fabs(r.x - x) < 0.01f && std::fabs(r.w - width) < 0.01f;
}

const char* kPage = R"(Project {
	name string {"TestProject"}
	children [1] {
		RootWindow {
			name string {"Top"}
			wide_page digit {240}
			children [4] {
				Composite { name string {"box"} wide_w digit {2} geometry rectangle {0 50 400 40} children [2] {
					ColorFace { name string {"start"} geometry rectangle {40 0 100 40} }
					ColorFace { name string {"end"} wide_x digit {2} geometry rectangle {300 0 100 40} }
				} }
				ColorFace { name string {"across"} wide_x digit {-1} wide_w digit {2} geometry rectangle {20 0 600 40} }
				ColorFace { name string {"right"} wide_x digit {1} geometry rectangle {500 0 100 40} }
				ColorFace { name string {"middle"} geometry rectangle {100 0 100 40} }
			}
		}
	}
})";

const char* kMap = R"(Project {
	name string {"MapProject"}
	children [1] {
		RootWindow {
			name string {"TopRoot"}
			children [1] {
				ScrollWindow {
					name string {"ScrollWindow"}
					geometry rectangle {0 0 640 440}
					children [1] {
						Composite {
							name string {"clip"}
							geometry rectangle {0 0 640 440}
							children [1] { Composite { name string {"space"} geometry rectangle {-100 0 1440 1080} } }
						}
					}
				}
			}
		}
	}
})";

} // namespace

TEST(wide_page_follows_the_sides_and_comes_back) {
    menu::Runtime rt(no_files());
    const std::shared_ptr<menu::LiveWidget> top = rt.start_layout(menu::parse_layout(std::string_view(kPage)))->child("Top");
    for (int again = 0; again < 2; ++again) {
        menu::fit_wide(*top, 100);
        CHECK(menu::wide_side(*top) == 100);
        CHECK(is(*top->child("across"), -80, 800) && is(*top->child("right"), 600, 100) && is(*top->child("middle"), 100, 100));
    }
    // What is in a wider box goes only where it says (not by its share of the box as well).
    const std::shared_ptr<menu::LiveWidget> box = top->child("box");
    menu::pack_page(*top, false);
    CHECK(is(*box, 0, 600) && is(*box->child("start"), 40, 100) && is(*box->child("end"), 500, 100));
    // A copy of a widget laid out wide follows from there.
    const std::shared_ptr<menu::LiveWidget> copy = top->child("across")->copy();
    copy->name = "copy";
    top->append(copy);
    menu::fit_wide(*top, 1000); // (at most what the page takes)
    CHECK(menu::wide_side(*top) == 240);
    CHECK(is(*top->child("across"), -220, 1080) && is(*copy, -220, 1080));
    menu::fit_wide(*top, 0);
    CHECK(is(*top->child("across"), 20, 600) && is(*top->child("right"), 500, 100) && is(*copy, 20, 600));
}

TEST(wide_page_leaves_the_others_and_shows_more_of_the_map) {
    menu::Runtime rt(no_files());
    const std::shared_ptr<menu::LiveWidget> map = rt.start_layout(menu::parse_layout(std::string_view(kMap)))->child("TopRoot");
    menu::fit_wide(*map, 0);
    CHECK(!map->data.has("wide_page"));
    menu::fit_wide(*map, 100);
    const std::shared_ptr<menu::LiveWidget> window = map->child("ScrollWindow"), clip = window->child("clip");
    CHECK(is(*window, -100, 840) && is(*clip, 0, 840) && is(*clip->child("space"), -100, 1440));
    menu::fit_wide(*map, 2000); // (a picture wider than the map: no more than the map)
    CHECK(is(*window, -400, 1440));
    menu::Runtime other(no_files());
    std::string plain = kPage;
    plain.replace(plain.find("wide_page digit {240}"), 21, "");
    const std::shared_ptr<menu::LiveWidget> page = other.start_layout(menu::parse_layout(std::string_view(plain)))->child("Top");
    menu::fit_wide(*page, 100);
    CHECK(menu::wide_side(*page) == 0 && is(*page->child("across"), 20, 600));
}

TEST(wide_page_clip_and_cursor) {
    // A clip across a wide page keeps its sides (a box's is cut to whole pixels).
    const menu::Rect r = menu::scissor({-106.5f, 0, 853, 440});
    CHECK(r.x == -106.5f && r.w == 853);
    // The pointer stays on the page, and goes beside the 640 of a wide one.
    CHECK(menu::cursor_aim(700, 100, 740, 120, 3).x == 640);
    CHECK(menu::cursor_aim(700, 100, 740, 120, 3, 106).x == 738);
}

// The lobby's pages: nothing of the list, the room and the cars ends short of the sides, and nothing runs past them.
TEST(wide_page_lobby_layout) {
    const std::optional<Bytes> file = menu::LobbyPage::reader(no_files())("projects/lobby/lobby.mproject");
    CHECK(file.has_value());
    if (!file) return;
    menu::Runtime rt(no_files());
    const std::shared_ptr<menu::LiveWidget> root =
        rt.start_layout(menu::parse_layout(std::string_view(reinterpret_cast<const char*>(file->data()), file->size())))->child("LobbyRoot");
    menu::fit_wide(*root, 100);
    const std::shared_ptr<menu::LiveWidget> room = root->child("Room"), cards = root->child("Cards"), rows = root->child("hidden");
    CHECK(is(*room->child("Players"), -100, 654) && is(*room->child("Players")->child("List"), 0, 646) && is(*rows->child("Player"), 0, 646));
    CHECK(is(*room->child("bg0l"), -100, 60) && is(*room->child("bg0m"), -40, 540) && is(*room->child("bg0r"), 500, 240));
    CHECK(is(*cards->child("Card0"), -80, 196 + 200.0f / 3) && is(*cards->child("Card2"), 324 + 200.0f / 3 * 2, 196 + 200.0f / 3));
}
