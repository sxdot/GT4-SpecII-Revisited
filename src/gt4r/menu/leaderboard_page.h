#pragma once

// The online leaderboard as a page of the game's own menus: a menu project of ours (projects/leaderboard: its layout and Adhoc
// script, embedded in the program) that a menu::Runtime runs beside the disc's, with the disc's pictures, fonts and sounds. This is
// what it needs of the program: the reader that has its files, and main::leaderboard, the object its script asks for the times.
//
//   LeaderboardPage page;                         // before the runtime, and outliving it
//   page.on_ask = ...;                            // the script wants these times: ask for them, then show() what comes
//   menu::Runtime rt(LeaderboardPage::reader(disc_reader), config);
//   rt.boot(), page.install(rt), rt.start_project(LeaderboardPage::kProject);
//
// Nothing here waits: show() is called when an answer is in, and the script sees `serial` change.

#include "gt4r/menu/runtime.h"
#include "gt4r/net/time_upload.h"

#include <functional>
#include <string>
#include <vector>

namespace gt4r::menu {

class LeaderboardPage {
public:
    using Filter = net::BoardQuery::Filter;
    using Row = net::BoardQuery::Row;
    static constexpr const char* kProject = "leaderboard";
    enum class State { Asking = 1, Ready = 2, Failed = 3 }; // (the script's STATE_*)
    enum Pick { kPickTrack = 1, kPickMaker = 2, kPickCar = 3 }; // (its PICK_*)
    struct Track {
        std::string label, name;
    };
    struct Car {
        std::string label, name, maker;
    };

    // The disc's files, and the project's.
    static FileReader reader(FileReader disc);
    // main::leaderboard, after boot().
    void install(Runtime& rt);

    // The times as asked for: `detailed` with the rows' details (BoardQuery::detailed).
    void show(State state, std::vector<Row> rows = {}, bool detailed = true);
    void set_tracks(std::vector<Track> tracks); // what the Track filter offers (put in order here)
    void set_cars(std::vector<Car> cars);
    // The cars, asked for when they are first offered (reading the disc's catalog takes a moment).
    std::function<std::vector<Car>()> cars_wanted;
    std::string player; // this player's name on the board
    bool named = false; // (one of their own)

    std::function<void(const std::string& course, const Filter& filter)> on_ask;
    std::function<void()> on_web; // the leaderboard's page on the web
    // The page cannot be shown ("" while it can): the disc lacks its pictures. Its script then ends by itself.
    const std::string& failure() const { return failure_; }

    // The rows as listed now, in the order chosen (tests).
    const Row* row(int i) const;

    static std::string lap_time(u32 ms);  // M'SS.mmm
    static std::string tuning(u8 bits);   // "Setup changed, upgraded parts" ("As sold" for none)
    // Whether the board keeps times of a course: not of the photo places, the cone courses, the test course's distances and the drag strip.
    static bool has_times(std::string_view course);
    static std::string plain(std::string text); // as the menus' texts have it: '%' begins their markup

private:
    void sort(int order);
    void pick(int what, int of);
    std::string summary() const;
    std::string note(int i) const;

    State state_ = State::Asking;
    int serial_ = 0;
    std::string course_;
    Filter filter_;
    bool detailed_ = true;
    std::vector<Row> rows_;
    std::vector<size_t> order_;
    std::vector<Track> tracks_;
    std::vector<Car> cars_;
    std::vector<std::string> makers_; // the names, in order
    std::vector<Track> offered_;      // the picker's rows
    int picking_ = 0;
    std::string failure_;
};

} // namespace gt4r::menu
