#pragma once

// A best lap sent to the online scoreboard: one message to the lobby directory (server/gt4r-directory, the same cookie as
// net/relay_directory.h), which hands it to the website. Sent again until answered; the same time twice is kept once.
// What makes a time hard to make up (docs/specs/scoreboard.md): a race ticket the directory gives at the run's start
// (RaceTicket), every lap of the run, and an official build's signature (lap_signature).

#include "gt4r/base/types.h"
#include "net/socket.h"

#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gt4r::net {

struct BestLap {
    std::string player; // this game's random id (32 hex digits)
    std::string name;   // what the board shows (at most 16 bytes)
    std::string disc;   // net::online_disc's id
    std::string course, car; // the disc's labels
    u32 time_ms = 0;
    std::string version; // the game's
    std::vector<u32> laps; // every lap of the run, in order (time_ms is the smallest)
    std::string ticket;    // the race ticket the directory gave at the run's start (RaceTicket)
    u8 tune = 0;           // how the car differed from the car as sold (kTune*; 0: stock)
    bool operator==(const BestLap&) const = default;
};

// BestLap::tune's bits: the car's settings (setup), its parts other than its tires, and its tires.
constexpr u8 kTuneSetup = 1, kTuneParts = 2, kTuneTires = 4;

// Whether this build can sign laps: an official build, given the key by GitHub Actions (cmake/scores_key.cmake).
bool can_sign_laps();
// The upload's signature (hex HMAC-SHA256 with `key`; the website's SpecIILapSignature); this build's own key without one.
std::string lap_signature(const BestLap& lap);
std::string lap_signature(ByteSpan key, const BestLap& lap);

// A race ticket, asked for when a run starts: the directory signs the time with the player, track and car, and the
// website takes an upload only with its run's ticket, once, and only when it is older than the laps it claims.
class RaceTicket {
public:
    enum class State { Idle, Asking, Ready, Failed };
    void set_server(std::string server) { server_ = std::move(server); }
    void start(std::string player, std::string course, std::string car);
    void poll(); // every frame
    State state() const { return state_; }
    const std::string& ticket() const { return ticket_; } // Ready
    bool is_for(const std::string& course, const std::string& car) const { return course == course_ && car == car_; }

private:
    void send();
    std::string server_, player_, course_, car_, ticket_;
    gt3r::net::Address address_;
    gt3r::net::UdpSocket socket_;
    State state_ = State::Idle;
    double started_ms_ = 0, sent_ms_ = 0;
    u64 cookie_ = 0;
};

// The online leaderboard as the directory gives it (BOARD_REQUEST, server/gt4r-directory): one track's 20 fastest, or with no
// track the fastest of each track, by stock and tuned or both. The rows come in as many answers as they need.
class BoardQuery {
public:
    enum class State { Idle, Asking, Ready, Failed };
    enum class Tune : u8 { Both = 0, Stock = 1, Tuned = 2 };
    // Which cars' times: the website's filters. A directory older than the details answers for the tune alone (detailed()).
    struct Filter {
        Tune tune = Tune::Both;
        u8 car_class = 0;  // kClasses' place (0: all)
        u8 drivetrain = 0; // kDrivetrains' place (0: all)
        std::string car;   // its label ("": all)
        bool needs_details() const { return car_class || drivetrain || !car.empty(); }
        bool operator==(const Filter&) const = default;
    };
    static constexpr const char* kClasses[] = {"", "GT300", "GT500", "Rally"};
    static constexpr const char* kDrivetrains[] = {"", "FF", "FR", "MR", "RR", "4WD"};
    struct Row {
        std::string course, course_name, player, car_name;
        u32 time_ms = 0;
        bool tuned = false;
        // With details (else as here):
        u8 tune = 0; // what was tuned (kTune*)
        std::string car;
        u8 car_class = 0, drivetrain = 0;
        u16 rank = 0;   // its place on its track
        u32 set_at = 0; // Unix time
    };
    static constexpr size_t kMaxRows = 200;

    void set_server(std::string server) { server_ = std::move(server); }
    // course "": the fastest of each track. Never waits: a server's name is looked up on a thread of its own.
    void start(std::string course, Filter filter);
    void start(std::string course, Tune tune) { start(std::move(course), Filter{tune, 0, 0, {}}); }
    void poll(); // every frame
    State state() const { return state_; }
    const std::vector<Row>& rows() const { return rows_; } // Ready
    const std::string& course() const { return course_; }
    const Filter& filter() const { return filter_; }
    // Ready: the rows have their details and are the filter's (false: from an older directory, which knows only the tune).
    bool detailed() const { return detailed_; }

    // A BOARD answer's body (after the cookie) into rows: false when it is not one. (Tests.)
    static bool read_answer(ByteSpan body, u8& status, u16& total, u16& offset, std::vector<Row>& rows, bool details = false);

private:
    void open();
    void send();
    std::string server_, course_;
    Filter filter_;
    bool detailed_ = false;
    std::vector<Row> rows_;
    gt3r::net::Address address_;
    gt3r::net::UdpSocket socket_;
    State state_ = State::Idle;
    double started_ms_ = 0, sent_ms_ = 0;
    u64 cookie_ = 0;
    struct Lookup { // shared with its thread, which may outlive this
        std::atomic<bool> done{false};
        gt3r::net::Address address;
        bool found = false;
    };
    std::shared_ptr<Lookup> lookup_;
};

class TimeUpload {
public:
    enum class State { Idle, Sending, Saved, Slower, Refused, Failed, Held };
    static constexpr double kRetryMs = 1500, kGiveUpMs = 12000; // (the directory waits up to 3 s for the website)

    // Where the directory is ("host" or "host:port"); empty: GT4R_DIRECTORY_HOST, else gtmods.site.
    void set_server(std::string server) { server_ = std::move(server); }
    void start(BestLap lap);
    void poll(); // every frame
    State state() const { return state_; }
    const BestLap& lap() const { return lap_; }
    int rank() const { return rank_; }                // Saved, Slower: the kept time's place on its track (0: not told); Held: waits for the site's administrators
    const std::string& error() const { return error_; } // Refused, Failed
    // An answer not yet taken (the caller notes a kept time once).
    bool take_answer() { return std::exchange(fresh_, false); }

private:
    void send();
    void end(State s, std::string error = {});

    std::string server_, error_, signature_;
    gt3r::net::Address address_;
    gt3r::net::UdpSocket socket_;
    BestLap lap_;
    State state_ = State::Idle;
    double started_ms_ = 0, sent_ms_ = 0;
    u64 cookie_ = 0;
    int rank_ = 0;
    bool fresh_ = false;
};

TimeUpload& time_upload();
RaceTicket& race_ticket();

} // namespace gt4r::net
