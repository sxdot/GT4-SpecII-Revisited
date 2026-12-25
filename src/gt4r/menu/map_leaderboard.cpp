#include "gt4r/menu/map_leaderboard.h"

#include "gt4r/base/app_words.h"
#include "gt4r/menu/layout.h"
#include "gt4r/menu/project.h"
#include "gt4r/menu/runtime.h"

namespace gt4r::menu {

using script::Args;
using script::Kind;
using script::Value;
using script::Vm;

namespace {

// As the layout has the map's other places (its light and camera theirs). The navigate regions are the place's square in the keys'
// grid, from its corner: a little right of Australia's and under it, left under the Original Circuits'.
constexpr const char* kPlace = R"(Composite {
    name string {"Leaderboard"}
    has_script digit {1}
    can_focus digit {1}
    tooltip digit {1}
    geometry rectangle {1012 994 88 72}
    navigate_source region {188 -226 252 -162}
    navigate_target region {188 -226 252 -162}
    tooltip_key string {"RevisitedLeaderboard"}
    children [2] {
        TextFace {
            name string {"label"}
            geometry rectangle {-21 46 130 50}
            text_color RGBA {77 77 77 255}
            font string {"tr_30"}
            align digit {1}
            scale_x digit {0.7}
            scale_y digit {0.65}
            text string {"Leaderboard"}
        }
        ModelFace {
            name string {"bg"}
            geometry rectangle {0 -18 88 72}
            model_set_path string {"race/trophy.mdl"}
            model_set_from_disk digit {1}
            model_translate vector3 {0 0.5 0}
            model_rotate vector3 {-10 25 0}
            view_angle digit {3.2}
            camera_trans [3] { digit {0} digit {7.2} digit {14} }
            camera_rotate [3] { digit {-25} digit {0} digit {0} }
            l0_pos [4] { digit {0} digit {0.629198} digit {0.777245} digit {0} }
            l0_amb RGBA {212 212 212 255}
            l0_dif RGBA {255 255 255 255}
            l0_spe RGBA {127 127 127 255}
        }
    }
})";

} // namespace

void add_map_leaderboard(Runtime& rt, LiveWidget& project) {
    const std::shared_ptr<LiveWidget> top = project.child("TopRoot");
    std::shared_ptr<LiveWidget> space = top;
    for (const char* name : {"ScrollWindow", "clip", "space"}) space = space ? space->child(name) : nullptr;
    if (!space || space->child("Leaderboard")) return;
    const std::string path = top->path();
    // The map's own on_enter(context, place) and on_leave(context, place): the icon turns, and turns back.
    for (const char* name : {"on_enter", "on_leave"})
        if (rt.vm().lookup(path + "::" + name).kind != Kind::Function) return;
    if (!rt.reader()("race/trophy.mdl")) return;

    const std::shared_ptr<LiveWidget> place = LiveWidget::build(parse_layout(std::string_view(kPlace)), nullptr, &rt);
    const AppWords words = app_words(rt.language());
    place->child("label")->set_property("text", Value::string(words.leaderboard));
    const std::shared_ptr<LiveWidget> notices = space->child("NoticeBase"); // (the places' speech bubbles stay over it)
    space->append(place, notices.get());
    if (Project* files = rt.project()) files->reword(path, "TOOLTIP|RevisitedLeaderboard", words.leaderboard_help);

    const std::weak_ptr<LiveWidget> weak = place;
    const auto turn = [&rt, weak, path](const char* name) {
        return Vm::native(name, [&rt, weak, function = path + "::" + name](Vm& vm, const Value&, Args a) {
            const Value args[] = {a.empty() ? Value{} : a[0], widget_value(weak.lock())};
            vm.call(vm.lookup(function), Args(args, 2));
            return Value::integer(1); // (as the other places': the event goes on)
        });
    };
    place->define("onEnter", turn("on_enter"));
    place->define("onLeave", turn("on_leave"));
    place->define("onActivate", Vm::native("onActivate", [&rt](Vm& vm, const Value&, Args) {
        const Value sound = vm.lookup("main::sound"), name = Value::string("next");
        if (sound.p) vm.call(vm.attribute(sound, "play"), Args(&name, 1));
        rt.ask_leaderboard();
        return Value::integer(2); // (taken)
    }));
}

} // namespace gt4r::menu
