#include "gt4r/net/net_race.h"

#include "base/log.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace gt4r::net {

namespace {

constexpr u32 kGoDelayMs = 1500;     // the host's start signal to the countdown's first step: every machine hears it before
constexpr double kClockEase = 0.05;  // racing, a correction of the start's moment runs our race at most 5 % fast or slow
constexpr double kUnits = 3000.0;

} // namespace

std::vector<size_t> seat_order(const OnlineRace& race) {
    std::vector<size_t> s;
    if (race.ours >= 0 && size_t(race.ours) < race.cars.size()) s.push_back(size_t(race.ours));
    for (size_t i = 0; i < race.cars.size(); ++i)
        if (int(i) != race.ours) s.push_back(i);
    return s;
}

NetRace::NetRace(gt3r::net::Session& net, OnlineRace race) : net_(&net), race_(std::move(race)), seats_(seat_order(race_)) {
    watch_ = race_.watch;
    for (size_t w = 0; w < seats_.size(); ++w) {
        const RaceCar& c = race_.cars[seats_[w]];
        Standing s;
        s.car = w, s.id = c.id, s.player = c.player, s.label = c.label, s.ours = w == 0 && !watch_;
        standing_.push_back(s);
    }
    hit_logged_.assign(seats_.size(), -1 << 30), seen_.assign(seats_.size(), -1), claimed_.assign(seats_.size(), false);
    taken_up_.assign(seats_.size(), 0);
    if (watch_) return;
    lost_ = !net.joined();
    if (net.is_host() && !race_.card.empty()) host_ = std::make_unique<WatchHost>(net, race_.card);
}

void NetRace::attach(sim::Session& race) {
    sim_ = &race;
    std::vector<NetField::CarInfo> info;
    for (size_t w = 0; w < seats_.size(); ++w) {
        const RaceCar& c = race_.cars[seats_[w]];
        info.push_back({c.id, c.player, c.asm_on, c.tcs_on, w < race.cars().size() ? race.record(w).p.top_speed.host() : 0.0f, c.local_cpu});
    }
    const u32 tick = field_ ? field_->tick() : 0;
    field_ = std::make_unique<NetField>(race, std::move(info), watch_ ? NetField::kNone : 0);
    field_->set_tick(tick);
    if (tire_change_) field_->set_tire_change(tire_change_);
    for (size_t w = 0; w < standing_.size(); ++w)
        if (standing_[w].retired && !standing_[w].ours) field_->set_gone(w);
    if (watch_) { // (what came while the race was made is late: the clock is read from what comes now)
        watch_->restart_clock();
        taken_up_.assign(standing_.size(), 0);
        phase_ = Phase::Loading;
        return;
    }
    for (size_t w = 1; w < standing_.size(); ++w) take_service(w);
}

void NetRace::set_tire_change(std::function<void(sim::Session& solo, RemoteCar& car)> make) {
    tire_change_ = std::move(make);
    if (field_ && tire_change_) field_->set_tire_change(tire_change_);
}

void NetRace::take_service(size_t car) {
    if (!field_ || car == 0 || car >= standing_.size()) return;
    const Bytes* block = net_->car_info(standing_[car].id);
    if (!block) return;
    const std::optional<CarService> s = service_of(*block);
    if (!s || s->round != race_.round || s->events.empty()) return;
    const size_t had = field_->remote(car).service().size();
    field_->add_service(car, s->events, clock_);
    if (pitted_.size() < standing_.size()) pitted_.resize(standing_.size(), 0), last_box_.resize(standing_.size(), -1);
    for (const ServiceEvent& e : s->events)
        if (e.kind == ServiceEvent::Box && e.clock > last_box_[car]) {
            // (the first block of a race may carry a stop from before we saw it: only a stop within the last 10 s)
            if (clock_ - s64(e.clock) < 10 * kUnits) pitted_[car] = 1;
            last_box_[car] = e.clock;
        }
    if (const size_t now = field_->remote(car).service().size(); now != had)
        LOG_INFO("Online: %s's car: %zu service events (newest: kind %d at %.2f s), at %.2f s here", standing_[car].player.c_str(), now, int(s->events.back().kind),
                 double(s->events.back().clock) / kUnits, double(clock_) / kUnits);
}

void NetRace::publish_service(s64 clock) {
    if (lost_ || !net_->joined() || net_->my_id() < 0) return;
    const Bytes* now = net_->car_info(u8(net_->my_id()));
    const std::vector<ServiceEvent> recent = service_.recent(clock);
    net_->set_car_info(with_service(now ? ByteSpan(*now) : ByteSpan(), {race_.round, recent}));
    if (!recent.empty())
        LOG_INFO("Online: our car's service sent at %.2f s: %zu events, the newest kind %d at %.2f s", double(clock) / kUnits, recent.size(), int(recent.back().kind), double(recent.back().clock) / kUnits);
}

int NetRace::world_of(u8 id) const {
    for (size_t w = 0; w < standing_.size(); ++w)
        if (standing_[w].id == id) return int(w);
    return -1;
}

void NetRace::handle(const gt3r::net::Event& e) {
    using K = gt3r::net::Event::Kind;
    const int w = world_of(e.player);
    switch (e.kind) {
    case K::Go:
        start_at_ = e.start_at_ms;
        if (phase_ == Phase::Loading) phase_ = Phase::Ready;
        break;
    case K::Finish:
        if (w > 0 && !standing_[size_t(w)].finished) {
            Standing& s = standing_[size_t(w)];
            s.finished = true;
            s.time_units = s64(std::llround(e.time * kUnits)), s.best_units = e.best >= 0 ? s64(std::llround(e.best * kUnits)) : -1;
            finishes_.push_back({size_t(w), s.time_units, s.best_units});
            if (field_) field_->set_finished(size_t(w));
            LOG_INFO("Online: %s finished in %.3f s", s.player.c_str(), e.time);
        }
        break;
    case K::Contact:
        if (w > 0 && field_) {
            const int target = world_of(e.target);
            if (target >= 0) field_->take_hit(size_t(w), e.contact, clock_, size_t(target));
        }
        break;
    case K::Flag: { // (the host: a warning about a player)
        const int by = world_of(e.flag.reporter);
        const std::string who = w >= 0 ? standing_[size_t(w)].player : std::string("a player");
        messages_.push_back({"Warning: " + who + " " + gt3r::net::flag_text(e.flag.kind), "flag " + std::to_string(e.player) + " " + std::to_string(int(e.flag.kind)),
                             by >= 0 ? standing_[size_t(by)].player : std::string()});
        break;
    }
    case K::Retire:
        if (w > 0 && !standing_[size_t(w)].retired) {
            standing_[size_t(w)].retired = true;
            if (field_) field_->set_gone(size_t(w));
            const std::string text = standing_[size_t(w)].player + " left the race";
            messages_.push_back({text, text, {}});
        }
        break;
    case K::Disconnected:
    case K::Rejected:
        lost_ = true;
        why_ = e.text;
        for (size_t k = 1; k < standing_.size(); ++k) {
            if (!standing_[k].finished) standing_[k].retired = true;
            if (field_) field_->set_gone(k);
        }
        messages_.push_back({"Connection lost: " + e.text, "lost", {}});
        if (phase_ != Phase::Over) phase_ = Phase::Racing; // (drive on alone)
        break;
    case K::Lobby: phase_ = Phase::Over; break;
    case K::CarInfo: // (a player's record, with what a pit stop did to his car since)
        if (w > 0) take_service(size_t(w));
        rest_.push_back(e);
        break;
    default: rest_.push_back(e); break;
    }
}

std::optional<gt3r::net::Event> NetRace::next_event() {
    if (rest_.empty()) return std::nullopt;
    gt3r::net::Event e = std::move(rest_.front());
    rest_.pop_front();
    return e;
}

// A race watched: its picture runs kDelayMs behind the newest state, so that a state is here before it is due; the host's
// clock is read from the states themselves.
void NetRace::frame_watch(double dt) {
    watch_->poll();
    if (const std::string why = watch_->ended(race_.round); !why.empty()) {
        why_ = why, phase_ = Phase::Over;
        return;
    }
    if (const std::optional<WatchNote>& n = watch_->note(); n && field_)
        for (Standing& s : standing_)
            if (const WatchLaps* c = n->of(s.id)) {
                if (c->retired && !s.retired && !s.finished) {
                    s.retired = true;
                    field_->set_gone(s.car);
                    const std::string text = s.player + " left the race";
                    messages_.push_back({text, text, {}});
                }
                // (his finish once the picture has come to it)
                if (c->finished && !s.finished && phase_ == Phase::Racing && c->finish_units >= 0 && clock_ >= c->finish_units) {
                    s.finished = true, s.time_units = c->finish_units, s.best_units = c->best_ms >= 0 ? c->best_ms * 3 : -1;
                    finishes_.push_back({s.car, s.time_units, s.best_units});
                    field_->set_finished(s.car);
                }
            }
    const std::optional<double> zero = watch_->race_zero();
    if (!zero || !field_) return;
    const double start = *zero + Spectator::kDelayMs;
    if (phase_ == Phase::Loading) {
        if (!watch_->note()) return;
        const s64 units = s64(std::floor((now() - start) * 3.0 / kClockPerStep)) * kClockPerStep;
        const s64 entry = std::max<s64>(units, -s64(10 * 60 - 1) * kClockPerStep); // (the start's hold: 10 s)
        entry_ = clock_ = entry;
        start_at_ = start + double(entry) / 3.0;
        phase_ = Phase::Racing, pace_.reset(), steps_done_ = 0;
        entry_ms_ = double(entry) / 3.0;
        LOG_INFO("Watch: the race taken up at %.2f s", double(entry) / kUnits);
        return;
    }
    const double refined = start + entry_ms_, ease = kClockEase * dt * 1000.0;
    start_at_ = std::clamp(refined, start_at_ - ease, start_at_ + ease);
}

std::optional<WatchLaps> NetRace::take_laps(size_t car, int counter, int laps, float v, float lap_length) {
    if (!watch_ || !field_ || car >= standing_.size() || !field_->has_state(car) || !watch_->note()) return std::nullopt;
    const WatchLaps* c = watch_->note()->of(standing_[car].id);
    if (!c) return std::nullopt;
    const s64 ms = clock_ / 3;
    if (taken_up_[car] && !laps_missed(*c, ms, counter, laps)) return std::nullopt;
    if (taken_up_[car]) LOG_INFO("Watch: %s's laps put right: %d, not %d", standing_[car].player.c_str(), c->laps, laps);
    taken_up_[car] = 1;
    return laps_at(*c, ms, v, lap_length);
}

// The host: what the relay cannot see of the race, while somebody watches it.
void NetRace::feed_spectators() {
    if (!host_ || lost_ || !field_ || phase_ != Phase::Racing || !host_->wanted(now())) return;
    std::vector<CarSnapshot> states;
    for (size_t w = 0; w < standing_.size(); ++w) {
        if (standing_[w].retired) continue;
        if (w == 0 || field_->local(w)) {
            if (const auto s = sent_.find(standing_[w].id); s != sent_.end()) states.push_back(s->second);
        } else if (const gt3r::net::Session::Remote* r = net_->remote(standing_[w].id)) states.push_back(r->snap);
    }
    WatchNote note;
    note.round = race_.round, note.cars = laps_;
    for (size_t w = 0; w < note.cars.size() && w < standing_.size(); ++w) {
        note.cars[w].id = standing_[w].id, note.cars[w].retired = standing_[w].retired;
        if (note.cars[w].finished && standing_[w].finished) note.cars[w].finish_units = standing_[w].time_units;
    }
    host_->run(now(), states, note);
}

void NetRace::log_traffic() {
    static const bool on = [] { const char* e = std::getenv("GT4R_NET_TRAFFIC"); return e && *e == '1'; }();
    if (!on || !net_->joined()) return;
    const double t = now();
    const gt3r::net::Session::Traffic& s = net_->traffic();
    if (logged_at_ > 0 && t - logged_at_ < 5000) return;
    if (logged_at_ > 0) {
        const double k = 8 / (t - logged_at_); // (bytes over ms: kbit/s)
        LOG_INFO("Online: sent %.1f kbit/s, %.1f of it for spectators (%d); %.0f datagrams/s", double(s.bytes - logged_.bytes) * k, double(s.spectate_bytes - logged_.spectate_bytes) * k,
                 spectators(), double(s.datagrams - logged_.datagrams) * k * 125);
    }
    logged_ = s, logged_at_ = t;
}

void NetRace::frame(double dt) {
    if (phase_ == Phase::Over) return;
    if (watch_) return frame_watch(dt);
    if (lost_ && phase_ == Phase::Loading) phase_ = Phase::Racing;
    net_->poll();
    while (std::optional<gt3r::net::Event> e = net_->next_event()) {
        handle(*e);
        if (phase_ == Phase::Over) return;
    }
    if (lost_) return;
    if (phase_ == Phase::Loading && field_) {
        if (!loaded_sent_) net_->loaded(), loaded_sent_ = true;
        if (net_->is_host() && !go_sent_ && net_->all_loaded()) {
            net_->go(kGoDelayMs), go_sent_ = true;
            while (std::optional<gt3r::net::Event> e = net_->next_event()) handle(*e);
        }
    }
    // The start's moment as the clocks' agreement refines it; racing, a correction is eased in (over a long link the estimate
    // moves by some ms whenever its best sample goes, and the whole picture with it).
    if (const double refined = net_->race_start_ms(); refined > 0 && phase_ != Phase::Loading) {
        const double ease = phase_ == Phase::Racing && start_at_ > 0 ? kClockEase * dt * 1000.0 : 1e300;
        start_at_ = std::clamp(refined, start_at_ - ease, start_at_ + ease);
    }
    if (phase_ == Phase::Ready && net_->now() >= start_at_) phase_ = Phase::Racing, pace_.reset(), steps_done_ = 0;
    if (!field_) return;
    for (size_t w = 1; w < standing_.size(); ++w) {
        const gt3r::net::Link l = net_->link(standing_[w].id);
        Standing& s = standing_[w];
        s.linked = l.known, s.direct = l.direct, s.rtt_ms = l.known ? l.rtt_ms : 0;
        field_->set_link(w, l.known ? l.rtt_ms : -1, race_.rules.ghost_ping_ms);
    }
    feed_spectators();
    log_traffic();
}

double NetRace::start_in() const { return phase_ == Phase::Ready ? std::max(0.0, (start_at_ - now()) / 1000.0) : 0.0; }

int NetRace::steps(double dt, int most) {
    if (phase_ != Phase::Racing) {
        pace_.reset();
        return 0;
    }
    if (lost_ || start_at_ <= 0) return pace_.advance(dt);
    const int n = pace_.follow((now() - start_at_) * 60.0 / 1000.0, steps_done_, most);
    // (ours: a frame that ran more than half a second of the race, behind the shared clock after a slow frame or a stall)
    if (n > 30) {
        ++catch_ups_, catch_up_steps_ += n;
        const auto now = std::chrono::steady_clock::now();
        if (now - catch_up_logged_ > std::chrono::seconds(5)) {
            LOG_INFO("Online: caught up with the race's clock: %d frames ran %lld steps (%.1f s) since the last line, %d this frame", catch_ups_,
                     catch_up_steps_, double(catch_up_steps_) / 60.0, n);
            catch_up_logged_ = now, catch_ups_ = 0, catch_up_steps_ = 0;
        }
    }
    return n;
}

void NetRace::before_step(s64 clock) {
    clock_ = clock;
    if (!field_) return;
    if (watch_) {
        for (size_t w = 0; w < standing_.size(); ++w)
            for (CarSnapshot& s : watch_->take_states(standing_[w].id, clock)) {
                // (a car standing in for one this disc has not may have fewer gears)
                if (sim_ && w < sim_->cars().size()) s.motion.gear = std::min<u8>(s.motion.gear, u8(std::max(1, sim_->spec(w).gears())));
                field_->receive(w, s, clock);
            }
        field_->take_flags(); // (its host judges)
    } else if (!lost_)
        for (size_t w = 1; w < standing_.size(); ++w)
            if (!field_->local(w))
                if (const gt3r::net::Session::Remote* r = net_->remote(standing_[w].id)) field_->receive(w, r->snap, clock);
    field_->before_step(clock);
}

void NetRace::after_step(s64 clock, const race::CarInput& ours, int laps) {
    clock_ = clock;
    if (!field_) return;
    field_->after_step(clock);
    if (watch_) return;
    service_.end_step(s32(clock));
    if (service_.take_changed()) publish_service(clock);
    const CarSnapshot s = field_->state(ours, clock, laps);
    // GT4R_NET_DEBUG=1: every half second where every car is here, by the race's clock (two machines' logs compare).
    static const bool debug = std::getenv("GT4R_NET_DEBUG") != nullptr;
    if (debug && sim_ && clock % (30 * kClockPerStep) == 0)
        for (size_t w = 0; w < standing_.size(); ++w) {
            const gt3r::sim::exact::Car& c = sim_->record(w);
            LOG_INFO("Online: clock %lld player %d at %.4f %.4f %.4f, %.2f km/h%s; a state %lld ms old; fuel %.3f, front grip %.4f, tread %.2f, hold %u", (long long)clock, int(standing_[w].id), double(c.pos.x.host()), double(c.pos.y.host()), double(c.pos.z.host()),
                     double(c.speed.host()) * 3.6, w && field_->ghost(w) ? " (ghost)" : "", w && field_->has_state(w) ? (long long)((clock - s64(field_->remote(w).latest().clock)) / 3) : 0LL,
                     double(sim_->fuel(w)), double(sim_->gt4_record(w).tires.tire[0].mu[0].host()), double(c.w[0].wear.host()), unsigned(c.hold));
        }
    if (!lost_ && net_->joined() && !retired_) {
        net_->send_state(s);
        if (host_) sent_[s.player] = s;
        for (size_t w = 1; w < standing_.size(); ++w)
            if (field_->local(w)) {
                const CarSnapshot cpu = field_->state(w, clock, sim_ ? sim_->record(w).laps : laps);
                net_->send_cpu_state(cpu);
                if (host_) sent_[cpu.player] = cpu;
            }
        ++states_sent_;
        for (const NetField::Sent& h : field_->hits()) {
            net_->send_contact(standing_[h.car].id, h.hit, field_->local(h.from) ? standing_[h.from].id : -1);
            s64& last = hit_logged_[h.car];
            if (clock - last > 3000) LOG_INFO("Online: our car hit %s's (%.0f N s) at %.2f s", standing_[h.car].player.c_str(), std::hypot(h.hit.jx, h.hit.jz), double(clock) / kUnits);
            last = clock;
        }
        for (const NetField::Flag& f : field_->take_flags()) net_->report_flag(standing_[f.car].id, f.kind, f.value);
        net_->poll(); // (out at once)
    }
    // A finish claimed against our own sight of it.
    for (size_t w = 1; w < standing_.size(); ++w)
        if (!claimed_[w] && standing_[w].finished && seen_[w] >= 0) claimed_[w] = true, field_->claim(w, double(standing_[w].time_units) / kUnits, double(seen_[w]) / kUnits);
}

void NetRace::set_progress(std::span<const double> distance, double lap) {
    if (field_) field_->set_progress(distance, lap);
}

void NetRace::finished(s64 units, s64 best_units) {
    if (watch_ || finish_sent_ || standing_.empty()) return;
    finish_sent_ = true;
    Standing& s = standing_[0];
    s.finished = true, s.time_units = units, s.best_units = best_units;
    if (field_) field_->set_finished(0);
    if (!lost_ && net_->joined()) net_->send_finish(double(units) / kUnits, best_units >= 0 ? double(best_units) / kUnits : -1.0);
    LOG_INFO("Online: finished in %.3f s; %u states sent, hits sent %u, applied %u", double(units) / kUnits, states_sent_, field_ ? field_->hits_sent() : 0, field_ ? field_->hits_applied() : 0);
    for (size_t w = 1; field_ && w < standing_.size(); ++w)
        LOG_INFO("Online: %s: %u states, last error %.3f m, round trip %.1f ms; %zu service events, %u runs again", standing_[w].player.c_str(), field_->remote(w).states(), double(field_->remote(w).last_error()),
                 standing_[w].rtt_ms, field_->remote(w).service().size(), field_->remote(w).reruns());
}

void NetRace::observed_finish(size_t car, s64 units) {
    if (watch_) return;
    if (car < seen_.size() && seen_[car] < 0) {
        seen_[car] = units;
        if (field_ && field_->local(car)) set_cpu_finish(car, units, -1);
    }
}

void NetRace::set_cpu_finish(size_t car, s64 units, s64 best_units) {
    if (!field_ || car >= standing_.size() || !field_->local(car) || standing_[car].finished) return;
    Standing& s = standing_[car];
    s.finished = true, s.time_units = units, s.best_units = best_units;
    field_->set_finished(car);
    if (!lost_ && net_->is_host()) net_->send_cpu_finish(s.id, double(units) / kUnits, best_units >= 0 ? double(best_units) / kUnits : -1.0);
}

void NetRace::retire() {
    if (watch_ || retired_) return;
    retired_ = true;
    if (!standing_.empty()) standing_[0].retired = !standing_[0].finished;
    if (!lost_ && net_->joined()) net_->retire();
}

std::vector<NetRace::Standing> NetRace::standings() const {
    std::vector<Standing> out = standing_;
    if (field_)
        for (size_t w = others(); w < out.size() && w < field_->size(); ++w) out[w].ghost = field_->ghost(w), out[w].ghost_reason = field_->ghost_reason(w), out[w].has_state = field_->has_state(w);
    return out;
}

bool NetRace::all_done() const {
    return std::all_of(standing_.begin(), standing_.end(), [](const Standing& s) { return s.finished || s.retired; });
}

} // namespace gt4r::net
