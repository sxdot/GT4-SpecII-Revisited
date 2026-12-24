#pragma once

// The car picker of the lobby's menu pages (docs/specs/lobby-pages.md): the app's car picker (car_picker.h) as lists for
// menu::LobbyPage, with the same options, the same favorites and recent cars and the same answer. It draws nothing: the lobby
// shows its rows and its car.

#include "gt4r/app/car_picker.h"
#include "gt4r/menu/lobby_page.h"

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gt4r {

class LobbyCarPicker {
public:
    LobbyCarPicker(App& app, std::shared_ptr<CarCatalog> cars, CarPickerOptions options, std::function<void(const PickedCar&)> chosen);

    bool done() const { return done_; }
    std::shared_ptr<const menu::LobbyRows> rows() const { return shown_; }
    const std::string& title() const { return title_; }
    std::string subtitle() const;
    int serial() const { return serial_; }     // another list
    int focus_row() const { return focus_; }   // the row it opens on
    void act(int row, const std::string& verb, int arg);
    void back(); // a list back; done at the first

    // The car the row chosen is of (none: "").
    struct Car {
        std::string label, name;
        int paint = 0;
        std::vector<std::string> facts;         // its lines of text
        std::array<float, 4> bars{-1, -1, -1, -1}; // car_performance's
    };
    const Car& car();

    // Find a car: the search's text, typed by the lobby. Taken once when it is asked for.
    bool take_search() { return std::exchange(search_asked_, false); }
    std::string& query() { return query_; }
    void searched(); // the text changed

private:
    enum class Page { Top, Makers, Cars, Find, Colors };
    struct State {
        Page page;
        std::string what; // Cars: the list's name
        int focus = 0;
    };
    struct Entry { // a car row
        const CarCatalog::Car* car = nullptr;
        int garage = -1;
    };

    void open(Page page, const std::string& what);
    void build(int focus);
    void list_cars(const std::string& what);
    void add_cars(menu::LobbyRows& rows, bool speeds);
    void find();
    void sort_by_speed(std::vector<Entry>& cars, bool fastest_first);
    float speed_of(const CarCatalog::Car* c);
    int paint_of(const std::string& label) const;
    bool favorite(const std::string& label) const;
    std::string garage_key(int at) const;
    void toggle_favorite(const Entry& e);
    void choose(const Entry& e);
    void finish(const PickedCar& picked);

    App& app_;
    std::shared_ptr<CarCatalog> cars_;
    CarPickerOptions o_;
    std::function<void(const PickedCar&)> chosen_;
    std::vector<const CarCatalog::Car*> allowed_;
    std::map<std::string, std::vector<const CarCatalog::Car*>> makers_;
    std::vector<std::string> maker_names_;
    std::vector<std::string> favorites_, garage_favorites_;
    std::vector<PickedCar> recent_;
    std::vector<State> stack_;
    std::vector<std::string> top_; // the first page's lists, in its order
    std::vector<Entry> list_;
    int first_car_ = 0; // the row of list_'s first (the search's rows before it)
    const CarCatalog::Car* color_car_ = nullptr;
    std::map<std::string, float> speeds_;
    std::string query_, title_;
    int sort_ = 0, max_power_ = 0, drive_ = 0;
    bool race_only_ = false, search_asked_ = false, done_ = false;
    std::shared_ptr<const menu::LobbyRows> shown_ = std::make_shared<const menu::LobbyRows>();
    int serial_ = 0, focus_ = 0, at_ = 0;
    Car car_;
    std::string car_key_ = "?";
};

} // namespace gt4r
