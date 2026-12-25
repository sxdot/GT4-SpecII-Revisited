#pragma once

// Watching another lobby's race (docs/specs/spectate.md). A spectator is not in the session: the relay server copies the race
// to it (the engine's net/spectate.h), a second or two late. Here: what the host tells of its race (the card: the cars and the
// rules, once; the note: the laps, as they change), the host's side that sends it while somebody watches, and the spectator's
// client.

#include "gt4r/net/car_choice.h"
#include "gt4r/net/car_state.h"
#include "gt4r/net/online_race.h"
#include "gt4r/race/race_flow.h"

#include "net/protocol.h"
#include "net/rendezvous.h"
#include "net/session.h"
#include "net/socket.h"
#include "net/spectate.h"

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gt4r::net {

// The race as its host's lobby loaded it, for a machine that was not in the lobby.
struct WatchCard {
    struct Car {
        u8 id = 0;
        std::string player;
        CarChoice choice;
    };
    std::string disc, course, lobby; // the disc's id (net::online_disc), the course's label, the lobby's name
    RaceRules rules;
    bool no_nitrous = false;
    u16 round = 0;
    std::vector<Car> cars; // in grid order
};
Bytes encode_card(const WatchCard& c);
std::optional<WatchCard> decode_card(ByteSpan data);
u32 card_id(ByteSpan data); // never 0

// The race of a card, every car as this disc builds it (`build`: Lobby::build_car), none of them ours.
using BuildCar = std::function<std::optional<sim::Equipment>(const CarChoice&, const std::string& course)>;
OnlineRace race_of(const WatchCard& c, const BuildCar& build);
// One car of a race by its player's choice (the lobby's Load makes them so too).
RaceCar race_car(u8 id, std::string player, const CarChoice& c, const std::string& course, bool no_nitrous, const BuildCar& build);

// Where each car is in its race by the host's flow (race/race_flow.h): what a car's state alone does not say.
struct WatchLaps {
    u8 id = 0;
    bool finished = false, retired = false;
    int counter = 0, laps = 0;
    s64 base_ms = 0, last_ms = -1, best_ms = -1, finish_units = -1;
    bool operator==(const WatchLaps&) const = default;
};
struct WatchNote {
    u16 round = 0;
    std::vector<WatchLaps> cars;
    const WatchLaps* of(u8 id) const;
};
Bytes encode_note(const WatchNote& n);
std::optional<WatchNote> decode_note(ByteSpan data);

// A car's laps at the spectator's moment `clock_ms` of the race, which runs behind the note's: a line the note has it past and
// the picture not yet is taken back. `v`: its distance along the lap.
WatchLaps laps_at(const WatchLaps& note, s64 clock_ms, float v, float lap_length);
// Whether a car already followed is to be put right by the note: the picture missed a line it crossed (a gap in the feed).
bool laps_missed(const WatchLaps& note, s64 clock_ms, int counter, int laps);

// The host's side. Costs nothing until the relay says somebody watches; then the cars the relay does not see pass by, about ten
// times a second, once however many watch.
class WatchHost {
public:
    explicit WatchHost(gt3r::net::Session& session, Bytes card);
    // Every frame. `states`: the newest state of each car; `note`: the race's laps.
    void run(double now_ms, std::span<const CarSnapshot> states, const WatchNote& note);
    bool wanted(double now_ms); // the relay's last word: somebody watches (asked first: the states need not be made else)
    int watching() const { return viewers_; }

private:
    void hear(double now_ms);
    gt3r::net::Session& session_;
    Bytes card_;
    u32 card_id_ = 0, card_there_ = 0;
    u64 seen_ = 0, parts_there_ = 0;
    int viewers_ = 0;
    double heard_ = -1e18, card_at_ = -1e18, fed_ = -1e18, noted_ = -1e18;
    size_t next_part_ = 0;
    Bytes note_;
    std::map<u8, u32> ticks_; // the states sent
};

// The spectator's client: asks the relay server for a lobby's race and keeps what it sends.
class Spectator {
public:
    enum class State {
        Asking,  // no answer yet
        Waiting, // the lobby is there, no race on
        Loading, // a race: its card is on its way
        Ready,   // the card is here
        Failed,  // error()
    };
    ~Spectator() { close(); }
    bool open(const std::string& server, const std::string& code, std::string* error = nullptr);
    void close();
    void poll(); // every frame

    State state() const { return state_; }
    const std::string& error() const { return error_; }
    const std::string& code() const { return code_; }
    int spectators() const { return spectators_; }
    const std::optional<WatchCard>& card() const { return card_; }
    const std::optional<WatchNote>& note() const { return note_; }
    // The race of `round` is still on, as far as the relay last said ("" : it is; else why not).
    std::string ended(u16 round) const;

    // The race's clock against ours, from the states that came since restart_clock: our time (net::now_ms) when the race's
    // clock stood at 0, by the state that came quickest. Not known before `least_ms` of them came.
    void restart_clock();
    std::optional<double> race_zero(double least_ms = 500) const;
    // The states of a car due by `clock` (1/3000 s), oldest first.
    std::vector<CarSnapshot> take_states(u8 id, s64 clock);
    u64 received_bytes() const { return bytes_; }

    static constexpr double kDelayMs = 1000;    // how far the picture runs behind the newest state
    static constexpr double kSilentMs = 6000;   // a server that says nothing at all
    static constexpr double kLostMs = 12000;    // one that fell silent

private:
    void ask(gt3r::net::Rv type);
    void take(ByteSpan data, double now);
    void fail(std::string why);
    gt3r::net::UdpSocket socket_;
    gt3r::net::Address server_;
    std::string code_, error_;
    State state_ = State::Failed;
    u64 cookie_ = 0, bytes_ = 0;
    double opened_ = 0, heard_ = 0, asked_ = -1e18, card_asked_ = -1e18;
    bool answered_ = false;
    gt3r::net::spectate::WatchState watch_ = gt3r::net::spectate::WatchState::Waiting;
    int spectators_ = 0;
    u16 round_ = 0;
    u32 card_id_ = 0;
    std::vector<Bytes> parts_;
    std::optional<WatchCard> card_;
    std::optional<WatchNote> note_;
    std::map<u8, std::deque<CarSnapshot>> states_;
    struct Sample {
        double at = 0, zero = 0;
    };
    std::deque<Sample> samples_; // a rising row of zeros: the front the least of the window
    double first_sample_ = -1;
};

// "<scheme>://join/<CODE>?server=<server>&watch=1": a join link that asks to watch. (An older game reads it as a plain join link.)
bool is_watch_link(std::string_view link);
// The lobby to watch asked for before the lobby's screen is there (--watch, a link), taken once.
struct WatchRequest {
    std::string server, code; // server "": the player's own
    bool link = false;        // from a link: another server than the player's own is asked about first
};
void request_watch(WatchRequest r);
std::optional<WatchRequest> take_watch_request();

} // namespace gt4r::net
