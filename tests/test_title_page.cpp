// What the app adds to the title (menu/title_page.h): Leaderboards and Resume race in its list, the subtitle, on a title made up
// here whose onInitialize builds its list from `button_list` as the disc's does.

#include "test_framework.h"

#include "gt4r/menu/runtime.h"
#include "gt4r/menu/runtime_internal.h"
#include "gt4r/menu/title_page.h"

#include <string>

using namespace gt4r;
using script::Value;

namespace {

const char* kArcade = R"(Project {
	name string {"ArcadeProject"}
	children [1] {
		RootWindow {
			name string {"TopRoot"}
			geometry rectangle {0 0 640 480}
			children [3] {
				Composite { name string {"SpecII"} geometry rectangle {215 265 204 31} children [1] { ImageFace { name string {"bg"} } } }
				ScrollBox { name string {"StartScroll"} geometry rectangle {160 332 320 68} children [2] {
					SelectBox { name string {"SelectBox"} geometry rectangle {-64 16 460 36} direction digit {1} border_width digit {64} }
					Composite { name string {"inc_arrow"} geometry rectangle {145 51 30 15} }
				} }
				Composite { name string {"hidden"} visible digit {0} geometry rectangle {0 0 320 24} children [3] {
					Composite { name string {"Arcade"} has_script digit {1} geometry rectangle {0 0 320 24} children [1] { TextFace { name string {"label"} key string {"Arcade Mode"} } } }
					Composite { name string {"GTmode"} has_script digit {1} geometry rectangle {0 0 320 24} children [1] { TextFace { name string {"label"} key string {"Granturismo Mode"} } } }
					Composite { name string {"Option"} has_script digit {1} geometry rectangle {0 0 320 24} children [1] { TextFace { name string {"label"} key string {"Options"} } } }
				} }
			}
		}
	}
})";

using Widget = std::shared_ptr<menu::LiveWidget>;

Widget title(menu::Runtime& rt) {
    const Widget page = rt.start_layout(menu::parse_layout(std::string_view(kArcade)))->child("TopRoot");
    const auto list = std::make_shared<script::Array>();
    for (const char* name : {"Arcade", "GTmode", "Option"}) list->items.push_back(menu::widget_value(page->child("hidden")->child(name)));
    Value v;
    v.kind = script::Kind::Array, v.p = list;
    page->define("button_list", v);
    page->define("last_focused_name");
    page->define("onInitialize", script::Vm::native("onInitialize", [list, weak = std::weak_ptr(page)](script::Vm&, const Value&, script::Args) {
        const Widget box = weak.lock()->child("StartScroll")->child("SelectBox");
        box->remove_children();
        for (const Value& row : list->items) box->append(row.as<menu::LiveWidget>()->copy());
        return Value{};
    }));
    return page;
}

Widget box_of(const Widget& page) { return page->child("StartScroll")->child("SelectBox"); }
std::string rows(const Widget& page) {
    std::string out;
    for (const Widget& w : box_of(page)->children) out += w->name + " ";
    return out;
}

std::optional<Bytes> nothing(const std::string&) { return std::nullopt; }

} // namespace

TEST(title_page_has_the_leaderboards) {
    menu::Runtime rt(nothing);
    const Widget page = title(rt);
    menu::dress_title(rt, *page->project(), true);
    rt.open_page(page, true);
    rt.settle();
    CHECK(rows(page) == "Arcade GTmode Leaderboards Option " && box_of(page)->index() == 0);
    CHECK(page->child("StartScroll")->data.rect("geometry")->h == 94 && box_of(page)->data.rect("geometry")->h == 36);
    CHECK(page->child("SpecII")->child("bg")->data.text("text") == "R-Spec");
    rt.key(menu::Key::Down), rt.settle();
    rt.key(menu::Key::Down), rt.settle();
    CHECK(!rt.take_leaderboard_asked());
    rt.key(menu::Key::Accept), rt.settle();
    CHECK(rt.take_leaderboard_asked() && !rt.take_resume_asked() && !rt.finished());
    CHECK(page->find("last_focused_name")->value.as_string() == "Leaderboards");
}

TEST(title_page_offers_a_suspended_race) {
    menu::Runtime rt(nothing);
    rt.title_resume = true;
    const Widget page = title(rt);
    menu::dress_title(rt, *page->project(), false);
    rt.open_page(page, true);
    rt.settle();
    CHECK(rows(page) == "ResumeRace Arcade GTmode Option " && box_of(page)->index() == 1); // (Arcade Mode is still the first choice)
    rt.key(menu::Key::Up), rt.settle();
    rt.key(menu::Key::Accept), rt.settle();
    CHECK(rt.take_resume_asked() && !rt.take_resume_asked());
    // The race gone: its row too, now and when the title opens again.
    rt.title_resume = false;
    menu::drop_title_resume(rt);
    CHECK(rows(page) == "Arcade GTmode Option " && box_of(page)->index() == 0 && page->focus.lock() == box_of(page)->children[0]);
    rt.open_page(page, true);
    rt.settle();
    CHECK(rows(page) == "Arcade GTmode Option ");
}
