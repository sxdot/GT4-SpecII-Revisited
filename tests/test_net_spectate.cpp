// Watching a race through the relay server (docs/specs/spectate.md): the card, the note, the laps a spectator takes up, the relay's
// side with real sessions on the loopback, and what the racers send with and without spectators.

#include "test_framework.h"

#include "gt4r/net/identity.h"
#include "gt4r/net/lobby.h"
#include "gt4r/net/spectate.h"
#include "gt4r/net/version_check.h"
#include "gt4r/race/race_flow.h"

#include "net/relay_server.h"
#include "net/spectate.h"
#include "net_ports.h"

#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace gt4r;
using gt3r::net::CarSnapshot;
using gt3r::net::Reader;
using gt3r::net::Rv;
using gt3r::net::Session;
using gt3r::net::Writer;
using gt3r::s64;
namespace sp = gt3r::net::spectate;

namespace {

void nap() { std::this_thread::sleep_for(std::chrono::milliseconds(1)); }

net::CarChoice choice(const char* label = "nsx_r_02") {
    net::CarChoice c;
    c.label = label, c.paint = 2, c.tire = 4, c.automatic = false, c.digest = 0x1122334455667788ull;
    return c;
}

net::WatchCard some_card(int cars = 3) {
    net::WatchCard c;
    c.disc = "gt4-specii", c.course = "r_tsukuba", c.lobby = "A lobby", c.round = 7, c.no_nitrous = true;
    c.rules.laps = 5, c.rules.tire_wear = true, c.rules.boost = 1;
    for (int i = 0; i < cars; ++i) c.cars.push_back({u8(i), "Player" + std::to_string(i), choice(i ? "s2000_99" : "nsx_r_02")});
    return c;
}

CarSnapshot snapshot(u8 id, u32 tick) {
    CarSnapshot s;
    s.player = id, s.tick = tick, s.clock = int(tick) * 50, s.motion.gear = 3;
    s.motion.pos[0] = std::bit_cast<u32>(float(tick)), s.motion.vel[0] = std::bit_cast<u32>(40.0f);
    s.input_count = 3;
    for (int i = 0; i < 3; ++i) s.inputs[i].flags = 7, s.inputs[i].kind = 3, s.inputs[i].throttle = u16(4096 - i);
    return s;
}

// A race of `players` machines through a relay server of the test's own.
struct World {
    struct Machine {
        Session session;
        net::Lobby lobby{session};
        std::optional<net::OnlineRace> race;
        Machine() { session.set_disc({"gt4-specii", "GT4 Spec II"}), session.set_game_tag(net::game_tag()); } // (as online_setup)
    };
    gt3r::net::RelayServer server;
    std::vector<std::unique_ptr<Machine>> m;
    std::vector<std::unique_ptr<net::Spectator>> watchers;
    std::unique_ptr<net::WatchHost> host;
    std::string at, error;
    double go = 0;
    u32 tick = 0;
    bool ok = false;

    World(int players, bool direct, bool allowed = true) {
        Session::set_advertise_lan(false);
        ok = test::on_free_port([&](u16 port) { return server.open(port, &error); });
        at = "127.0.0.1:" + std::to_string(server.port());
        for (int i = 0; ok && i < players; ++i) {
            m.push_back(std::make_unique<Machine>());
            Session& s = m.back()->session;
            if (!direct) s.set_block_direct(true), s.set_punch_give_up_ms(300);
            const std::string name = "P" + std::to_string(i);
            if (i == 0) {
                m[0]->lobby.disc_id = "gt4-specii";
                m[0]->lobby.allow_spectators(allowed);
                ok = s.host_via(at, name, "", 0, &error);
            } else ok = s.join_code(at, code(), name, "", 0, &error);
            m.back()->lobby.begin(name);
            ok = ok && until([&] { return i == 0 ? gt3r::net::valid_code(code()) : m[size_t(i)]->lobby.active() && m[0]->lobby.count() == i + 1 && m[0]->lobby.heard(i) && m[size_t(i)]->lobby.heard(0); });
        }
        if (!ok) std::printf("  %s\n", error.c_str());
    }
    std::string code() const { return m[0]->session.code(); }

    // One millisecond or so of everything: the sessions' frames, and the race's steps at 60 a second.
    void turn() {
        server.step(0);
        for (auto& w : watchers) w->poll();
        if (!go) {
            for (auto& x : m) x->lobby.poll();
        } else {
            const u32 due = u32((gt3r::net::now_ms() - go) * 60 / 1000);
            const bool step = due > tick;
            if (step) tick = due;
            for (size_t i = 0; i < m.size(); ++i) {
                Session& s = m[i]->session;
                if (step) s.send_state(snapshot(u8(s.my_id()), tick));
                s.poll();
                while (s.next_event()) {}
            }
            if (host) {
                std::vector<CarSnapshot> states{snapshot(0, tick)};
                net::WatchNote note;
                note.round = m[0]->race->round;
                for (size_t i = 0; i < m.size(); ++i) {
                    if (i)
                        if (const Session::Remote* r = m[0]->session.remote(u8(i))) states.push_back(r->snap);
                    note.cars.push_back({u8(i), false, false, 2, 1, 61000, 61000, 61000, -1});
                }
                host->run(gt3r::net::now_ms(), states, note);
            }
        }
        nap();
    }
    bool until(const std::function<bool()>& done, int ms = 12000) {
        for (const double end = gt3r::net::now_ms() + ms; gt3r::net::now_ms() < end;) {
            turn();
            if (done()) return true;
        }
        return false;
    }
    void run(int ms) { until([] { return false; }, ms); }

    bool start_race() {
        for (auto& x : m) x->lobby.enter_sync();
        if (!until([&] {
                for (auto& x : m)
                    if (!x->lobby.synced()) return false;
                return true;
            })) return false;
        for (auto& x : m) x->lobby.change([](net::Member& r) { r.choice = choice(), r.sequence = 8; });
        m[0]->lobby.want_race("tsukuba");
        if (!until([&] {
                bool all = true;
                for (auto& x : m) {
                    if (!x->race) x->race = x->lobby.take_race();
                    all = all && x->race;
                }
                return all;
            }, 20000)) return false;
        go = gt3r::net::now_ms();
        if (!m[0]->race->card.empty()) host = std::make_unique<net::WatchHost>(m[0]->session, m[0]->race->card);
        return true;
    }
    net::Spectator& watch() {
        watchers.push_back(std::make_unique<net::Spectator>());
        watchers.back()->open(at, code());
        return *watchers.back();
    }
    // Bytes a second each racer sends over `ms`; `spectate`: the part of the host's that is for the spectators.
    std::vector<double> upload(int ms, double* spectate = nullptr) {
        std::vector<Session::Traffic> before;
        for (auto& x : m) before.push_back(x->session.traffic());
        const double from = gt3r::net::now_ms();
        run(ms);
        const double s = (gt3r::net::now_ms() - from) / 1000;
        std::vector<double> out;
        for (size_t i = 0; i < m.size(); ++i) out.push_back(double(m[i]->session.traffic().bytes - before[i].bytes) / s);
        if (spectate) *spectate = double(m[0]->session.traffic().spectate_bytes - before[0].spectate_bytes) / s;
        return out;
    }
};

// What the relay tells the lobby directory of a session.
struct Info {
    int open = -1, flags = -1, spectators = -1;
};
Info session_info(gt3r::net::RelayServer& server, const std::string& code) {
    Info info;
    gt3r::net::Address from;
    gt3r::net::resolve("127.0.0.1", 9, from);
    server.set_send_hook([&](const gt3r::net::Address&, ByteSpan d) {
        Rv type;
        Reader r(d);
        if (!gt3r::net::rv_parse(d, type, r) || type != Rv::SessionInfo) return;
        r.str(), info.open = r.u8_(), info.flags = r.u8_(), info.spectators = r.u16_();
    });
    Writer w = gt3r::net::rv_request(Rv::SessionQuery, 0, {});
    w.str(code);
    gt3r::net::rv_pad(w);
    server.receive(from, w.data, gt3r::net::now_ms());
    server.set_send_hook({});
    return info;
}

} // namespace

TEST(net_spectate_card) {
    net::WatchCard c = some_card();
    c.cars[1].choice.garage = true;
    for (size_t i = 0; i < c.cars[1].choice.equipment.bytes.size(); ++i) c.cars[1].choice.equipment.bytes[i] = u8(i * 5);
    c.cars[2].id = u8(gt3r::net::kCpuId + 3);
    const Bytes b = net::encode_card(c);
    const std::optional<net::WatchCard> d = net::decode_card(b);
    CHECK(d && d->disc == c.disc && d->course == c.course && d->lobby == c.lobby && d->round == 7 && d->no_nitrous && d->rules.laps == 5 && d->rules.tire_wear && d->rules.boost == 1);
    CHECK(d->cars.size() == 3 && d->cars[1].choice == c.cars[1].choice && d->cars[2].id == c.cars[2].id && d->cars[0].player == "Player0");
    CHECK(net::card_id(b) != 0 && net::card_id(b) == net::card_id(net::encode_card(*d)));
    // Cut anywhere: nothing, and no crash. A course that would leave its folder: nothing.
    for (size_t n = 0; n < b.size(); ++n) CHECK(!net::decode_card(ByteSpan(b.data(), n)));
    c.course = "../secret";
    CHECK(!net::decode_card(net::encode_card(c)));
    // None of the cars is the spectator's; a CPU car is known by its id.
    const net::OnlineRace race = net::race_of(*d, {});
    CHECK(race.ours == -1 && race.round == 7 && race.cars.size() == 3 && !race.cars[0].cpu && race.cars[2].cpu);
}

TEST(net_spectate_note) {
    net::WatchNote n;
    n.round = 9;
    n.cars.push_back({0, false, false, 3, 2, 124000, 61000, 60500, -1});
    n.cars.push_back({1, true, false, 6, 5, 300000, 59000, 59000, 3 * 301234});
    n.cars.push_back({16, false, true, 0, 0, 0, -1, -1, -1});
    const Bytes b = net::encode_note(n);
    const std::optional<net::WatchNote> d = net::decode_note(b);
    CHECK(d && d->round == 9 && d->cars == n.cars && d->of(16) && d->of(16)->retired && !d->of(5));
    for (size_t k = 0; k < b.size(); ++k) CHECK(!net::decode_note(ByteSpan(b.data(), k)));
}

TEST(net_spectate_laps) {
    // The picture runs behind the host's note: a line crossed since is taken back.
    const net::WatchLaps note{0, false, false, 3, 2, 124000, 61000, 60500, -1};
    const net::WatchLaps after = net::laps_at(note, 125000, 10, 2000), before = net::laps_at(note, 123500, 1990, 2000);
    CHECK(after == note);
    CHECK(before.laps == 1 && before.counter == 2 && before.base_ms == 63000 && before.last_ms == -1);
    // On the grid, short of the line: not crossed yet though the note says so.
    CHECK(net::laps_at({0, false, false, 1, 0, 800, -1, -1, -1}, 500, 1980, 2000).counter == 0);
    CHECK(net::laps_at({0, false, false, 1, 0, 800, -1, -1, -1}, 1500, 20, 2000).counter == 1);
    // Finished by the note, not yet in the picture.
    const net::WatchLaps done{0, true, false, 6, 5, 240000, 60000, 59000, 3 * 300000};
    CHECK(!net::laps_at(done, 299000, 1990, 2000).finished && net::laps_at(done, 299000, 1990, 2000).laps == 4);
    CHECK(net::laps_at(done, 300500, 10, 2000).finished);
    // A line the picture missed is put right, one it is about to reach is not.
    CHECK(net::laps_missed(note, 127000, 2, 1) && !net::laps_missed(note, 124500, 2, 1) && !net::laps_missed(note, 127000, 3, 2));
}

// A race's flow taken up in the middle, and during the start's hold.
TEST(net_spectate_flow) {
    race::FlowSetup setup;
    setup.laps = 3, setup.player = race::FlowSetup::kNobody, setup.lap_length = 1000;
    std::vector<race::CarState> cars(2);
    cars[0].course_v = 990, cars[1].course_v = 400;
    race::RaceFlow flow(setup, cars);
    flow.enter(3 * 100000);
    flow.enter_car(0, {2, 1, 60000, 60000, 60000, -1}, 990);
    flow.enter_car(1, {2, 1, 70000, 70000, 70000, -1}, 400);
    CHECK(!flow.player_finished());
    cars[0].course_v = 5, cars[1].course_v = 410;
    flow.step(cars);
    CHECK(flow.car(0).laps_done == 2 && flow.car(1).laps_done == 1 && !flow.player_finished());
    CHECK(flow.car(0).last_lap_ms > 39000 && flow.car(0).last_lap_ms < 41000);
    CHECK(!flow.everyone_in([](size_t) { return false; }) && flow.everyone_in([](size_t) { return true; }));
    // Taken up five seconds before the start: the cars stand until then.
    race::RaceFlow held(setup, cars);
    held.enter(-3 * 5000);
    int steps = 0;
    while (held.holding() && steps < 2000) held.step(cars), ++steps;
    CHECK(steps > 290 && steps < 310);
}

TEST(net_spectate_links) {
    CHECK(net::is_watch_link("gt4specii://join/ABCD2345?server=relay.test&watch=1") && net::is_watch_link("gt4specii://join/ABCD2345?watch=1"));
    CHECK(!net::is_watch_link("gt4specii://join/ABCD2345?server=relay.test") && !net::is_watch_link("gt4specii://join/ABCD2345") && !net::is_watch_link("gt4specii://join/ABCD2345?watch=10"));
    net::request_watch({"relay.test", "ABCD2345", true});
    const auto r = net::take_watch_request();
    CHECK(r && r->server == "relay.test" && r->link && !net::take_watch_request());
}

// A race of three watched by somebody who comes late, leaves and comes back; the racers through the relay, and directly.
TEST(net_spectate_race) {
    for (const bool direct : {false, true}) {
        World w(3, direct);
        CHECK(w.ok);
        // Before the race the lobby can be asked for: it waits. The directory hears both.
        net::Spectator& early = w.watch();
        CHECK(w.until([&] { return early.state() == net::Spectator::State::Waiting; }));
        CHECK(session_info(w.server, w.code()).open == 1 && session_info(w.server, w.code()).flags == sp::kAllowed);
        CHECK(w.start_race());
        CHECK(w.until([&] { return early.state() == net::Spectator::State::Ready; }));
        CHECK(early.card()->cars.size() == 3 && early.card()->course == "tsukuba" && early.card()->cars[2].player == "P2");
        CHECK(session_info(w.server, w.code()).flags == (sp::kAllowed | sp::kRacing) && session_info(w.server, w.code()).spectators == 1);
        CHECK(w.m[0]->lobby.count() == 3); // (no place in the session)
        // Late: the card and the note at once, every car's states in order, the clock within a tenth of a second of the race's.
        w.run(1500);
        net::Spectator& late = w.watch();
        CHECK(w.until([&] { return late.state() == net::Spectator::State::Ready && late.note() && late.race_zero(); }));
        CHECK(std::abs(*late.race_zero() - w.go) < 100 && late.note()->cars.size() == 3);
        late.take_states(0, 1 << 30), late.take_states(1, 1 << 30), late.take_states(2, 1 << 30);
        w.run(2000);
        for (u8 id = 0; id < 3; ++id) {
            const std::vector<CarSnapshot> s = late.take_states(id, 1 << 30);
            std::printf("  %s car %d: %zu states in 2 s\n", direct ? "direct " : "relayed", id, s.size());
            CHECK(s.size() >= 12 && s.size() <= 24);
            for (size_t i = 1; i < s.size(); ++i) CHECK(s[i].clock > s[i - 1].clock && s[i].motion.gear == 3);
        }
        CHECK(w.server.spectators().viewers() == 2);
        // Both leave: the host stops sending for them.
        early.close(), late.close();
        CHECK(w.until([&] { return w.server.spectators().viewers() == 0 && !w.host->wanted(gt3r::net::now_ms()); }));
        double spectate = -1;
        w.upload(500, &spectate);
        CHECK(spectate == 0);
        // And back, then the race ends: they wait for the next.
        net::Spectator& again = w.watch();
        CHECK(w.until([&] { return again.state() == net::Spectator::State::Ready; }));
        const u16 round = again.card()->round;
        CHECK(again.ended(round).empty());
        w.host.reset(), w.go = 0;
        for (auto& x : w.m) x->lobby.end_race();
        CHECK(w.until([&] { return again.state() == net::Spectator::State::Waiting; }) && !again.ended(round).empty());
        // The lobby closes.
        w.m[0]->lobby.end();
        CHECK(w.until([&] { return again.state() == net::Spectator::State::Failed; }) && again.error().find("closed") != std::string::npos);
    }
}

// The racers' upload: the same with nobody, one and eight watching but for the host's one copy of the cars the relay does not see.
TEST(net_spectate_upload) {
    for (const bool direct : {false, true}) {
        World w(4, direct);
        CHECK(w.ok && w.start_race());
        w.run(1000);
        const std::vector<double> none = w.upload(3000);
        double one_extra = 0, many_extra = 0;
        w.watch();
        CHECK(w.until([&] { return w.watchers[0]->state() == net::Spectator::State::Ready; }));
        w.run(1500);
        const std::vector<double> one = w.upload(3000, &one_extra);
        for (int i = 0; i < 7; ++i) w.watch();
        CHECK(w.until([&] { return w.server.spectators().viewers() == 8; }));
        w.run(1500);
        const std::vector<double> eight = w.upload(3000, &many_extra);
        for (size_t i = 0; i < none.size(); ++i)
            std::printf("  %s %s: upload %.1f kbit/s with nobody watching, %.1f with one, %.1f with eight\n", direct ? "direct " : "relayed",
                        i ? "guest" : "host ", none[i] * 8 / 1000, one[i] * 8 / 1000, eight[i] * 8 / 1000);
        std::printf("  %s host's part for spectators: %.1f kbit/s for one, %.1f for eight\n", direct ? "direct " : "relayed", one_extra * 8 / 1000, many_extra * 8 / 1000);
        // A guest sends nothing for them (a slow machine's own unevenness aside).
        for (size_t i = 1; i < none.size(); ++i) CHECK(one[i] < none[i] * 1.1 + 500 && eight[i] < none[i] * 1.1 + 500);
        // The host's part does not grow with them, and is only a note when the relay carries the race anyway.
        CHECK(many_extra < one_extra * 1.3 + 200);
        CHECK(one_extra < (direct ? 7000 : 1000));
    }
}

TEST(net_spectate_forbidden) {
    World w(2, false, false);
    CHECK(w.ok && w.start_race());
    CHECK(w.m[0]->race->card.empty() && session_info(w.server, w.code()).flags == 0);
    net::Spectator& s = w.watch();
    CHECK(w.until([&] { return s.state() == net::Spectator::State::Failed; }));
    CHECK(s.error().find("does not allow") != std::string::npos && w.server.spectators().viewers() == 0);
    // Allowed, then forbidden while somebody waits: they are sent away.
    World o(1, false);
    CHECK(o.ok);
    net::Spectator& p = o.watch();
    CHECK(o.until([&] { return p.state() == net::Spectator::State::Waiting; }));
    o.m[0]->lobby.allow_spectators(false);
    CHECK(o.until([&] { return p.state() == net::Spectator::State::Failed; }));
}

// An older game hosts: its keepalives say nothing of spectators. Its session lives as before and cannot be watched.
TEST(net_spectate_old_host) {
    gt3r::net::RelayServer server;
    std::string error;
    CHECK(test::on_free_port([&](u16 port) { return server.open(port, &error); }));
    gt3r::net::Address host, viewer;
    CHECK(gt3r::net::resolve("127.0.0.1", 40001, host) && gt3r::net::resolve("127.0.0.1", 40002, viewer));
    std::string code;
    int state = -1;
    server.set_send_hook([&](const gt3r::net::Address&, ByteSpan d) {
        Rv type;
        Reader r(d);
        if (!gt3r::net::rv_parse(d, type, r)) return;
        if (type == Rv::Registered) code = r.str();
        if (type == Rv::WatchInfo) state = r.u8_();
    });
    const double now = gt3r::net::now_ms();
    const auto request = [&](Rv type, const gt3r::net::Address& from) { return gt3r::net::rv_request(type, server.cookie_for(from, now), net::this_version()); };
    const auto send = [&](Writer w, const gt3r::net::Address& from) {
        gt3r::net::put_game_tag(w, net::game_tag());
        gt3r::net::rv_pad(w);
        server.receive(from, w.data, now);
    };
    Writer reg = request(Rv::Register, host);
    gt3r::net::put_u64(reg, 77), reg.u8_(0); // (no addresses of its own)
    send(reg, host);
    CHECK(gt3r::net::valid_code(code));
    Writer keep = request(Rv::Keepalive, host);
    keep.str(code), gt3r::net::put_u64(keep, 77);
    send(keep, host);
    const Info info = session_info(server, code); // (takes the hook)
    CHECK(info.open == 1 && info.flags == 0);
    server.set_send_hook([&](const gt3r::net::Address&, ByteSpan d) {
        Rv type;
        Reader r(d);
        if (gt3r::net::rv_parse(d, type, r) && type == Rv::WatchInfo) state = r.u8_();
    });
    Writer watch = request(Rv::Watch, viewer);
    watch.str(code);
    send(watch, viewer);
    CHECK(state == int(sp::WatchState::NotAllowed));
}

// A relay server without spectators says nothing to a Watch: the spectator is told so, and does not wait for ever.
TEST(net_spectate_old_relay) {
    gt3r::net::UdpSocket silent;
    CHECK(silent.open_local(0));
    static double t;
    t = 1000;
    gt3r::net::set_clock([] { return t; });
    net::Spectator s;
    CHECK(s.open("127.0.0.1:" + std::to_string(silent.local_port()), "ABCD2345"));
    for (int i = 0; i < 100 && s.state() != net::Spectator::State::Failed; ++i) t += 100, s.poll();
    gt3r::net::set_clock(nullptr);
    CHECK(s.state() == net::Spectator::State::Failed && s.error().find("may not offer") != std::string::npos);
}
