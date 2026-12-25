// The online leaderboard's place on Gran Turismo mode's map (menu/map_leaderboard.h), on a map made up here.

#include "test_framework.h"

#include "gt4r/menu/map_leaderboard.h"
#include "gt4r/menu/runtime.h"
#include "gt4r/menu/runtime_internal.h"

#include <utility>
#include <string>

using namespace gt4r;
using script::Value;

namespace {

const char* kMap = R"(Project {
	name string {"GTmodeProject"}
	children [1] {
		RootWindow {
			name string {"TopRoot"}
			geometry rectangle {0 0 640 480}
			children [1] {
				ScrollWindow { name string {"ScrollWindow"} geometry rectangle {0 0 640 440} children [1] {
					Composite { name string {"clip"} children [1] {
						Composite { name string {"space"} geometry rectangle {0 0 1440 1080} children [2] {
							Composite { name string {"DealerAustralia"} can_focus digit {1} geometry rectangle {826 951 88 36}
								navigate_source region {294 -215 358 -151} navigate_target region {294 -215 358 -151} }
							Composite { name string {"NoticeBase"} geometry rectangle {0 0 640 480} }
						} }
					} }
				} }
			}
		}
	}
})";

std::optional<Bytes> emblem(const std::string& path) { return path == "race/trophy.mdl" ? std::optional<Bytes>(Bytes(4, 0)) : std::nullopt; }

} // namespace

TEST(map_leaderboard_is_a_place_that_asks_for_it) {
    menu::Runtime rt(emblem);
    const auto top = rt.start_layout(menu::parse_layout(std::string_view(kMap)))->child("TopRoot");
    rt.open_page(top, true);
    rt.settle();
    const auto space = top->child("ScrollWindow")->child("clip")->child("space");
    std::string heard;
    for (const char* name : {"on_enter", "on_leave"})
        top->define(name, script::Vm::native(name, [&heard, name](script::Vm&, const Value&, script::Args a) {
            const auto w = a.size() > 1 ? a[1].as<menu::LiveWidget>() : nullptr;
            heard += std::string(name) + " " + (w ? w->name : "?") + ";";
            return Value{};
        }));
    menu::add_map_leaderboard(rt, *top->project());
    menu::add_map_leaderboard(rt, *top->project()); // (once)
    CHECK(space->children.size() == 3 && space->children[1]->name == "Leaderboard" && space->children[2]->name == "NoticeBase");
    rt.set_focus(*top, space->child("DealerAustralia"));
    rt.settle();
    rt.key(menu::Key::Right);
    rt.settle();
    CHECK(top->focus.lock() == space->child("Leaderboard") && heard == "on_enter Leaderboard;");
    CHECK(!rt.take_leaderboard_asked());
    rt.key(menu::Key::Accept);
    rt.settle();
    CHECK(rt.take_leaderboard_asked() && !rt.take_leaderboard_asked() && !rt.finished());
    rt.key(menu::Key::Left);
    rt.settle();
    CHECK(top->focus.lock() == space->child("DealerAustralia") && heard == "on_enter Leaderboard;on_leave Leaderboard;");
}

TEST(map_leaderboard_needs_the_map_and_the_emblem) {
    menu::Runtime rt([](const std::string&) -> std::optional<Bytes> { return std::nullopt; });
    const auto top = rt.start_layout(menu::parse_layout(std::string_view(kMap)))->child("TopRoot");
    rt.open_page(top, true);
    rt.settle();
    for (const char* name : {"on_enter", "on_leave"}) top->define(name, script::Vm::native(name, [](script::Vm&, const Value&, script::Args) { return Value{}; }));
    menu::add_map_leaderboard(rt, *top->project());
    CHECK(!top->child("ScrollWindow")->child("clip")->child("space")->child("Leaderboard"));
}

TEST(map_leaderboard_is_named_in_the_menus_language) {
    for (const auto& [language, name] : {std::pair{"US", "Leaderboard"}, std::pair{"ES", "Clasificación"}, std::pair{"FR", "Classements"},
                                         std::pair{"IT", "Classifiche"}, std::pair{"DE", "Bestenlisten"}}) {
        menu::Runtime::Config config;
        config.language = language;
        menu::Runtime rt(emblem, config);
        const auto top = rt.start_layout(menu::parse_layout(std::string_view(kMap)))->child("TopRoot");
        rt.open_page(top, true);
        rt.settle();
        for (const char* w : {"on_enter", "on_leave"}) top->define(w, script::Vm::native(w, [](script::Vm&, const Value&, script::Args) { return Value{}; }));
        menu::add_map_leaderboard(rt, *top->project());
        const auto place = top->child("ScrollWindow")->child("clip")->child("space")->child("Leaderboard");
        CHECK(place && place->child("label")->data.text("text") == name);
    }
}
