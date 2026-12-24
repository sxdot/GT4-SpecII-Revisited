#pragma once

// The highlighted car's real 3D showroom model (car/menu/<model> from the disc, in its paint) for the
// app's own pages: the car picker's preview panel and the online lobby's YOUR CAR card. It reuses the
// menus' car faces (MenuCars) through synthetic normal (not "advanced" stage) CarFaces, so loading
// is on MenuCars' workers, a few cars stay built, and scrolling never waits on the disc: while a car
// loads (or without a GPU, --no-gpu) draw() returns false and the caller keeps the disc's small
// picture (CarIcon) it drew underneath.
//
// draw_grid() is the same for several cars at once (the lobby's View cars page): one face per card
// slot, one MenuCars, one frame, so every card's model stays built while the page is shown.

#include <SDL3/SDL_rect.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gt4r {

class App;
class MenuCars;
namespace menu {
struct LiveWidget;
}

class CarPreview3D {
public:
    CarPreview3D();
    ~CarPreview3D();
    CarPreview3D(const CarPreview3D&) = delete;
    CarPreview3D& operator=(const CarPreview3D&) = delete;

    // Draws `label` in paint `paint` into `dst` (UI units, the app pages' 640 x 360), asking for the
    // `neighbors` (label, paint) too so scrolling to them is immediate. True when the model was drawn;
    // false while it loads or when 3D is unavailable, so the caller's fallback picture stays.
    bool draw(App& app, const std::string& label, int paint, const SDL_FRect& dst,
              const std::vector<std::pair<std::string, int>>& neighbors = {}, bool spin = false);

    struct Card {
        std::string label;
        int paint = 0;
        SDL_FRect dst{};
        bool modeled = false; // out: the model was drawn (else the caller's fallback stays)
        bool spin = false;    // the car slowly 360-spins by itself (turntable motion)
    };
    // Draws every card's model in one frame (slots are kept by position between calls). Each card's
    // `modeled` says whether its model was drawn.
    void draw_grid(App& app, std::vector<Card>& cards);

private:
    struct Slot {
        std::shared_ptr<menu::LiveWidget> face; // the synthetic CarFace, kept so its car stays built
        std::string shown;                      // label#paint the face is set to
        int spin_age = 0;                       // frames since the spin started (close -> back -> spin)
        bool spinning = false;                  // the slot is in its spin (switching car/paint keeps it going)
    };
    Slot& slot(size_t i);
    void point(Slot& slot, const std::string& label, int paint);
    void apply_spin(Slot& slot, bool spin); // close -> back -> slow 360 spin (car_preview3d.cpp)

    std::unique_ptr<MenuCars> cars_; // made on first use, when the app has a GPU
    std::vector<Slot> slots_;
    unsigned long long frame_ = 0; // MenuCars' picture count for this preview
};

} // namespace gt4r
