#pragma once

// The online lobby's car choosing with GT4 Revisited 0.3.0's makers section: the shared
// makers/classes pages (engine app/lobby_pickers.h, copied from GT4 Revisited) over Spec II's
// own catalog, garage and paints. Same options and callbacks as the app's car picker
// (car_picker.h), so the lobby's rules, garage cars and favorites work as before; only the
// choosing screen is GT4's makers page (maker tiles, then the maker's cars and paints).

#include "gt4r/app/car_picker.h"

#include <functional>
#include <memory>

namespace gt4r {

class App;
class Screen;

std::unique_ptr<Screen> make_makers_picker(App& app, std::shared_ptr<CarCatalog> cars, CarPickerOptions options,
                                           std::function<void(const PickedCar&)> chosen);

} // namespace gt4r
