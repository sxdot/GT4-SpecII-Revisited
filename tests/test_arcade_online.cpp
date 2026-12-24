// Online Battle on Arcade's Mode Selection page (menu/arcade_online.h), on a page made up here whose script hides the button as
// Spec II's does.

#include "test_framework.h"

#include "gt4r/menu/arcade_online.h"
#include "gt4r/menu/runtime.h"
#include "gt4r/menu/runtime_internal.h"

#include <string_view>
#include <utility>

using namespace gt4r;
using script::Value;

namespace {

const char* kArcade = R"(Project {
	name string {"ArcadeProject"}
	children [2] {
		RootWindow {
			name string {"GameRoot"}
			geometry rectangle {0 0 640 480}
			children [3] {
				ImageFace { name string {"LANBattleBG"} geometry rectangle {403 153 237 285} }
				Button { name string {"TimeTrial"} can_focus digit {1} geometry rectangle {398 50 172 116} }
				Button { name string {"LANBattle"} can_focus digit {1} geometry rectangle {398 290 172 116} }
			}
		}
		RootWindow {
			name string {"OtherRoot"}
			geometry rectangle {0 0 640 480}
			children [1] { Button { name string {"LANBattle"} can_focus digit {1} geometry rectangle {398 290 172 116} } }
		}
	}
})";

bool shown(const std::shared_ptr<menu::LiveWidget>& page, const char* name) { return page->child(name)->data.number("visible", 1) != 0; }

// The page opened, its onInitialize hiding what Spec II's hides.
std::shared_ptr<menu::LiveWidget> opened(menu::Runtime& rt, const char* name) {
    const auto page = rt.start_layout(menu::parse_layout(std::string_view(kArcade)))->child(name);
    page->define("onInitialize", script::Vm::native("onInitialize", [weak = std::weak_ptr(page)](script::Vm&, const Value&, script::Args) {
        for (const char* w : {"LANBattle", "LANBattleBG"})
            if (const auto hidden = weak.lock()->child(w)) hidden->set_property("visible", Value::integer(0));
        return Value{};
    }));
    rt.open_page(page, true);
    rt.settle();
    return page;
}

std::optional<Bytes> nothing(const std::string&) { return std::nullopt; }

} // namespace

TEST(arcade_online_shows_the_hidden_button) {
    menu::Runtime rt(nothing);
    rt.network_adaptor = true;
    const auto page = opened(rt, "GameRoot");
    CHECK(shown(page, "LANBattle") && shown(page, "LANBattleBG"));
    rt.set_focus(*page, page->child("TimeTrial"));
    rt.settle();
    rt.key(menu::Key::Down);
    rt.settle();
    CHECK(page->focus.lock() == page->child("LANBattle"));
}

TEST(arcade_online_needs_online_races_and_its_page) {
    menu::Runtime off(nothing);
    const auto page = opened(off, "GameRoot");
    CHECK(!shown(page, "LANBattle") && !shown(page, "LANBattleBG"));
    menu::Runtime on(nothing);
    on.network_adaptor = true;
    CHECK(!shown(opened(on, "OtherRoot"), "LANBattle"));
}

TEST(arcade_online_is_named_in_the_discs_languages) {
    static constexpr std::pair<const char*, const char*> kNames[] = {
        {"US", "Online Battle"}, {"ES", "Batalla en línea"}, {"FR", "Combat en ligne"}, {"IT", "Sfida online"}, {"DE", "Online-Kampf"}};
    for (const auto& [language, name] : kNames) {
        const menu::ArcadeOnlineText t = menu::arcade_online_text(language);
        CHECK(t.name && std::string_view(t.name) == name && t.help && std::string_view(t.help).find(name) != std::string_view::npos);
    }
    CHECK(!menu::arcade_online_text("JP").name);
}
