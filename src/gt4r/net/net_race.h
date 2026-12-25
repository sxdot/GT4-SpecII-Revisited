#pragma once

#include <chrono>

// An online race on a session (docs/specs/net.md "Race"): from the race being loaded to the results, it owns the shared engine's
// net::Session (polling, the start handshake, the cars' states, finishes, hits). The race's own step stays the caller's: every
// frame, frame(); then as many steps as steps() says, each before_step() - the step - after_step().

#include "gt4r/net/net_field.h"
#include "gt4r/net/online_race.h"
#include "gt4r/net/spectate.h"
#include "race/interp.h"

#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gt4r::net {

// The order a machine builds the race's cars in: its own first, then the others in grid order (indices into OnlineRace::cars;
// the place on the grid of each is that index).
std::vector<size_t> seat_order(const OnlineRace& race);

class NetRace {
public:
    // A race watched (OnlineRace::watch) reads its cars from that client and sends nothing: `net` is not touched then.
    NetRace(gt3r::net::Session& net, OnlineRace race);
    bool watching() const { return watch_ != nullptr; }

    const OnlineRace& race() const { return race_; }
    const std::vector<size_t>& seats() const { return seats_; } // world car -> OnlineRace::cars
    // The race's session once its cars are built in the order of seats(); again when the race is set up anew. Before it, frame()
    // only polls.
    void attach(sim::Session& race);
    NetField* field() { return field_.get(); }
    const NetField* field() const { return field_.get(); }

    enum class Phase {
        Loading, // the players' machines set the race up
        Ready,   // the host has given the start; its moment is still to come
        Racing,  // steps run
        Over,    // the host is back in its lobby, or we left
    };
    Phase phase() const { return phase_; }
    // Everything up to the next step: the network's events, the start, the round trips. `dt`: the frame's time (s).
    void frame(double dt);
    // Steps to run now (none before the start; after a stall at most `most` a frame), by the clock all the machines share; and the
    // way into the step after them (0 .. 1), for the blend between steps, by the same clock.
    // The steps to run this frame: by the clock the machines share, at most `most` (ours: as many as it takes, so a slow frame
    // or a stall is caught up at once, a jump, not the race played fast for seconds afterwards).
    int steps(double dt, int most = 1200);
    float alpha() const { return pace_.alpha(); }
    // A race watched: where its clock is taken up (1/3000 s, negative in the start's hold), once, as the phase becomes Racing.
    std::optional<s64> take_entry() { return std::exchange(entry_, std::nullopt); }
    // Each car's laps by the host, for the race's own flow: a car's at its first state here and whenever a line was missed
    // (`counter`, `laps`: as the flow has them; `v`: its place along the lap).
    std::optional<WatchLaps> take_laps(size_t car, int counter, int laps, float v, float lap_length);
    // The host: the race's laps after a step, for whoever watches (WatchHost); `cars` in the world's order, their ids filled here.
    void set_laps(std::vector<WatchLaps> cars) { laps_ = std::move(cars); }
    bool has_spectators() const { return host_ && host_->watching() > 0; }
    int spectators() const { return watch_ ? watch_->spectators() : host_ ? host_->watching() : 0; }
    // Seconds until the start's moment (the countdown's first step); 0 from it on.
    double start_in() const;

    // A step of the race: `clock` the race's, in units of 1/3000 s, 50 a step, negative while the start's hold runs
    // (race_clock(hold_left, clock)): at its start, and at its end with the input our car took and its laps done.
    void before_step(s64 clock);
    void after_step(s64 clock, const race::CarInput& ours, int laps);
    static s64 race_clock(int hold_left, s64 clock) { return hold_left > 1 ? -s64(hold_left - 1) * kClockPerStep : clock; }
    // Each car's distance from the start (crossings x the lap + its place in it), after a step.
    void set_progress(std::span<const double> distance, double lap);
    // What changed our car outside its state in the step that ends at `clock` (a pit stop: net/car_service.h; each step's hold
    // counter too), given before after_step: sent with our car-info block when there is something new.
    void service(const ServiceEvent& e) { service_.add(e); }
    // Another player's car stood in its pit box since the last ask (its service's newest Box event, once): for "Pitting in...".
    bool take_pitted(size_t car) {
        if (car >= pitted_.size() || !pitted_[car]) return false;
        pitted_[car] = 0;
        return true;
    }
    const ServiceLog& service_log() const { return service_; }
    // The pit stop's tire change on the other cars' predictions (NetField::set_tire_change), kept for a race set up anew.
    void set_tire_change(std::function<void(sim::Session& solo, RemoteCar& car)> make);
    // Our car finished (the race's time and the best lap in units of 1/3000 s; -1 no lap); a car our race saw finish.
    void finished(s64 units, s64 best_units);
    void observed_finish(size_t car, s64 units);
    void set_cpu_finish(size_t car, s64 units, s64 best_units);
    // We leave the race (the lobby's session stays).
    void retire();

    // A car as the race's display and the results need it, in the world's order.
    struct Standing {
        size_t car = 0; // the world's index
        u8 id = 0;
        std::string player, label;
        bool ours = false;
        bool finished = false; // by its owner
        s64 time_units = -1, best_units = -1;
        bool retired = false;  // left the race
        bool ghost = false;
        const char* ghost_reason = "";
        bool has_state = false;
        bool linked = false, direct = false;
        double rtt_ms = 0;
    };
    std::vector<Standing> standings() const;
    bool car_gone(size_t car) const { return car < standing_.size() && standing_[car].retired; }
    // The other cars' finishes as their owners sent them, not yet taken: for the race's own flow.
    struct Finish {
        size_t car = 0;
        s64 units = 0, best = -1;
    };
    std::vector<Finish> take_finishes() { return std::exchange(finishes_, {}); }
    bool all_done() const; // every car still in the race has finished

    bool over() const { return phase_ == Phase::Over; }
    bool lost() const { return lost_; }                  // the connection is gone: our car races on alone
    const std::string& ended_why() const { return why_; } // "" when the race ended as races do
    // What to tell the player ("Anna left the race"), oldest first. `key` is the same for the same news (a warning: its
    // player and kind, whoever saw it); `by` is who saw a warning ("" for other news).
    struct Message {
        std::string text, key, by;
    };
    std::vector<Message> take_messages() { return std::exchange(messages_, {}); }
    // Events the race has no use for (the lobby's).
    std::optional<gt3r::net::Event> next_event();

    u32 states_sent() const { return states_sent_; }

private:
    void handle(const gt3r::net::Event& e);
    int world_of(u8 id) const;
    void take_service(size_t car);
    std::vector<u8> pitted_;       // per car: a new Box event not yet asked for (take_pitted)
    std::vector<s32> last_box_;    // per car: the clock of the newest Box event seen    // a car's section of its car-info block
    void publish_service(s64 clock);  // ours
    void frame_watch(double dt);
    void feed_spectators();
    double now() const { return watch_ ? gt3r::net::now_ms() : net_->now(); }
    // The first of the cars that are not ours.
    size_t others() const { return watch_ ? 0 : 1; }
    std::shared_ptr<Spectator> watch_;
    std::optional<s64> entry_;
    double entry_ms_ = 0;
    std::vector<u8> taken_up_; // per car: its laps taken (take_laps)
    std::unique_ptr<WatchHost> host_;
    std::vector<WatchLaps> laps_;
    std::map<u8, CarSnapshot> sent_; // the host's own cars' newest states
    void log_traffic(); // GT4R_NET_TRAFFIC=1: what this machine sends, every five seconds
    gt3r::net::Session::Traffic logged_;
    double logged_at_ = 0;

    gt3r::net::Session* net_;
    OnlineRace race_;
    std::vector<size_t> seats_;
    std::unique_ptr<NetField> field_;
    sim::Session* sim_ = nullptr;
    std::vector<Standing> standing_;
    Phase phase_ = Phase::Loading;
    bool loaded_sent_ = false, go_sent_ = false, lost_ = false, finish_sent_ = false, retired_ = false;
    double start_at_ = 0; // our clock (net::Session::now) at the countdown's first step
    long long steps_done_ = 0;
    gt3r::race::FixedStep pace_{60.0};
    int catch_ups_ = 0;
    long long catch_up_steps_ = 0;
    std::chrono::steady_clock::time_point catch_up_logged_{};
    s64 clock_ = -1 << 30;
    std::vector<Finish> finishes_;
    std::vector<s64> hit_logged_; // (the log's: when a hit with each car was last)
    std::vector<s64> seen_;       // our race's own sight of each car's finish (-1 none)
    std::vector<bool> claimed_;
    std::vector<Message> messages_;
    std::deque<gt3r::net::Event> rest_;
    std::string why_;
    u32 states_sent_ = 0;
    ServiceLog service_;
    std::function<void(sim::Session& solo, RemoteCar& car)> tire_change_;
};

} // namespace gt4r::net
