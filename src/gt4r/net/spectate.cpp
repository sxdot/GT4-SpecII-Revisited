#include "gt4r/net/spectate.h"

#include "gt4r/net/identity.h"
#include "gt4r/net/version_check.h"

#include "base/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace gt4r::net {

namespace {

namespace rv = gt3r::net;
namespace sp = gt3r::net::spectate;
using rv::Reader;
using rv::Rv;
using rv::Writer;

constexpr u8 kCardVersion = 1, kNoteVersion = 1;
constexpr double kWatchEvery = 2000, kFirstEvery = 500; // the spectator's asking, until the first answer and after it
constexpr double kClockWindow = 10000;                  // the states the clock is read from
constexpr double kNewLobbyMs = 1500;                    // a refusal is not taken yet this soon after asking
constexpr size_t kKept = 128;                           // states kept a car (12 s)

u32 ms32(s64 v) { return v < 0 ? 0 : u32(std::min<s64>(v, 0xFFFFFFF0) + 1); }
s64 ms64(u32 v) { return s64(v) - 1; }

} // namespace

// ---- The card.

Bytes encode_card(const WatchCard& c) {
    Writer w;
    w.u8_(kCardVersion);
    w.str(c.disc), w.str(c.course), w.str(c.lobby);
    w.u16_(c.round);
    w.u8_(u8(std::clamp(c.rules.laps, 0, 255)));
    w.u8_(u8((c.rules.tire_wear ? 1 : 0) | (c.no_nitrous ? 2 : 0)));
    w.u8_(u8(c.rules.handicap)), w.u8_(u8(c.rules.boost)), w.u8_(u8(c.rules.penalty)), w.u8_(u8(c.rules.heavy));
    w.u8_(u8(c.cars.size()));
    for (const WatchCard::Car& car : c.cars) {
        Writer choice;
        write_choice(choice, car.choice);
        w.u8_(car.id), w.str(car.player);
        w.u16_(u16(choice.data.size())); // (its reader takes what follows as sections of its own)
        w.bytes(choice.data);
    }
    return std::move(w.data);
}

std::optional<WatchCard> decode_card(ByteSpan data) {
    Reader r(data);
    if (r.u8_() != kCardVersion) return std::nullopt;
    WatchCard c;
    c.disc = r.str(), c.course = r.str(), c.lobby = r.str();
    c.round = r.u16_();
    c.rules.laps = std::clamp(int(r.u8_()), 1, 99);
    const u8 flags = r.u8_();
    c.rules.tire_wear = flags & 1, c.no_nitrous = flags & 2;
    c.rules.handicap = r.u8_(), c.rules.boost = std::min<int>(r.u8_(), 2), c.rules.penalty = std::min<int>(r.u8_(), 2), c.rules.heavy = r.u8_();
    const int n = r.u8_();
    if (!r.ok() || n < 1 || n > rv::kMaxRaceCars) return std::nullopt;
    // (it becomes a file's name)
    if (c.course.empty() || c.course.size() > 63 || !std::all_of(c.course.begin(), c.course.end(), [](char ch) { return std::isalnum(u8(ch)) || ch == '_' || ch == '-'; })) return std::nullopt;
    for (int i = 0; i < n; ++i) {
        WatchCard::Car car;
        car.id = r.u8_(), car.player = r.str();
        const ByteSpan b = r.bytes(r.u16_());
        if (!r.ok() || sp::car_bit(car.id) < 0) return std::nullopt;
        for (const WatchCard::Car& other : c.cars)
            if (other.id == car.id) return std::nullopt;
        Reader in(b);
        if (!read_choice(in, car.choice)) return std::nullopt;
        c.cars.push_back(std::move(car));
    }
    return c;
}

u32 card_id(ByteSpan data) {
    u32 h = 2166136261u;
    for (u8 b : data) h = (h ^ b) * 16777619u;
    return h ? h : 1;
}

RaceCar race_car(u8 id, std::string player, const CarChoice& c, const std::string& course, bool no_nitrous, const BuildCar& build) {
    RaceCar car;
    car.id = id, car.player = std::move(player);
    car.label = c.label, car.paint = c.paint;
    if (c.garage) car.condition = c.condition, car.equipment = c.equipment;
    if (build) car.equipment = build(c, course);
    car.automatic = c.automatic, car.asm_on = c.asm_on, car.tcs_on = c.tcs_on, car.wheel_aid = c.wheel_aid, car.driver = c.driver;
    car.digest = c.digest;
    // The host's No nitrous rule: every car's nitrous strength 0 (no share of the output, no meter), on every machine alike.
    if (no_nitrous && car.equipment) car.equipment->set_b(u32(sim::Equipment::NosSetting), 0);
    return car;
}

OnlineRace race_of(const WatchCard& c, const BuildCar& build) {
    OnlineRace race;
    race.course = c.course, race.rules = c.rules, race.round = c.round, race.ours = -1;
    for (const WatchCard::Car& car : c.cars) {
        race.cars.push_back(race_car(car.id, car.player, car.choice, c.course, c.no_nitrous, build));
        race.cars.back().cpu = rv::is_cpu_id(car.id);
    }
    return race;
}

// ---- The note.

const WatchLaps* WatchNote::of(u8 id) const {
    for (const WatchLaps& c : cars)
        if (c.id == id) return &c;
    return nullptr;
}

Bytes encode_note(const WatchNote& n) {
    Writer w;
    w.u8_(kNoteVersion), w.u16_(n.round), w.u8_(u8(n.cars.size()));
    for (const WatchLaps& c : n.cars) {
        w.u8_(c.id), w.u8_(u8((c.finished ? 1 : 0) | (c.retired ? 2 : 0)));
        w.u8_(u8(std::clamp(c.counter, 0, 255))), w.u8_(u8(std::clamp(c.laps, 0, 255)));
        w.u32_(u32(std::max<s64>(c.base_ms, 0))), w.u32_(ms32(c.last_ms)), w.u32_(ms32(c.best_ms));
        if (c.finished) w.u32_(ms32(c.finish_units));
    }
    return std::move(w.data);
}

std::optional<WatchNote> decode_note(ByteSpan data) {
    Reader r(data);
    if (r.u8_() != kNoteVersion) return std::nullopt;
    WatchNote n;
    n.round = r.u16_();
    const int cars = r.u8_();
    for (int i = 0; i < cars && r.ok(); ++i) {
        WatchLaps c;
        c.id = r.u8_();
        const u8 flags = r.u8_();
        c.finished = flags & 1, c.retired = flags & 2;
        c.counter = r.u8_(), c.laps = r.u8_();
        c.base_ms = r.u32_(), c.last_ms = ms64(r.u32_()), c.best_ms = ms64(r.u32_());
        if (c.finished) c.finish_units = ms64(r.u32_());
        n.cars.push_back(c);
    }
    if (!r.ok()) return std::nullopt;
    return n;
}

WatchLaps laps_at(const WatchLaps& note, s64 clock_ms, float v, float lap_length) {
    WatchLaps c = note;
    if (c.finished && c.finish_units / 3 > clock_ms) { // (its last lap's end is the finish: the base stays the lap's start)
        c.finished = false, c.finish_units = -1;
        if (c.laps > 0 && c.last_ms >= 0) {
            --c.laps, --c.counter;
            if (c.base_ms > clock_ms) c.base_ms = std::max<s64>(0, c.base_ms - c.last_ms);
            if (c.best_ms == c.last_ms) c.best_ms = -1;
            c.last_ms = -1;
        }
        return c;
    }
    if (!c.finished && c.laps > 0 && c.base_ms > clock_ms) {
        --c.laps, --c.counter;
        c.base_ms = c.last_ms >= 0 ? std::max<s64>(0, c.base_ms - c.last_ms) : 0;
        if (c.best_ms == c.last_ms) c.best_ms = -1;
        c.last_ms = -1;
    }
    // The grid stands short of the line: the first crossing counts no lap, so the car's place tells whether it was.
    if (c.counter == 1 && c.laps == 0 && clock_ms < 30000 && lap_length > 0 && v > lap_length * 0.5f) c.counter = 0;
    return c;
}

bool laps_missed(const WatchLaps& note, s64 clock_ms, int counter, int laps) {
    if (note.finished && note.finish_units / 3 + 1500 > clock_ms) return false;
    if (note.laps > laps) return note.finished || note.base_ms + 1500 <= clock_ms;
    return note.laps == 0 && laps == 0 && note.counter > counter && clock_ms > 45000;
}

// ---- The host.

WatchHost::WatchHost(rv::Session& session, Bytes card) : session_(session), card_(std::move(card)), card_id_(card_id(card_)) {
    if (card_.size() > sp::kCardPartSize * sp::kMaxCardParts) {
        LOG_WARN("Online: the race cannot be watched: its card takes %zu bytes", card_.size());
        card_.clear();
    }
}

void WatchHost::hear(double now) {
    const std::optional<Bytes> told = session_.take_spectate();
    if (!told) return;
    Reader r(*told);
    const int viewers = r.u16_();
    const u64 seen = rv::get_u64(r);
    const u32 there = r.u32_();
    const u64 parts = rv::get_u64(r);
    if (!r.ok()) return;
    if ((viewers > 0) != (viewers_ > 0)) LOG_INFO("Online: %s", viewers ? "somebody watches the race" : "nobody watches the race any more");
    viewers_ = viewers, seen_ = seen, card_there_ = there, parts_there_ = parts, heard_ = now;
}

bool WatchHost::wanted(double now) {
    hear(now);
    // (the relay speaks every second while somebody watches: silent for five, it is gone)
    return !card_.empty() && viewers_ > 0 && now - heard_ < 5000;
}

void WatchHost::run(double now, std::span<const CarSnapshot> states, const WatchNote& note) {
    if (!wanted(now)) return;
    const size_t parts = (card_.size() + sp::kCardPartSize - 1) / sp::kCardPartSize;
    if (now - card_at_ >= 100) {
        const u64 there = card_there_ == card_id_ ? parts_there_ : 0;
        const u64 all = parts >= 64 ? ~u64(0) : (u64(1) << parts) - 1;
        if ((there & all) != all) {
            // (the relay's word of what it has comes a second late: the parts in turn meanwhile)
            for (size_t k = 0; k < parts; ++k) {
                const size_t i = next_part_++ % parts;
                if (there >> i & 1) continue;
                Writer w;
                w.u32_(card_id_), w.u8_(u8(i)), w.u8_(u8(parts));
                const size_t at = i * sp::kCardPartSize;
                w.bytes(ByteSpan(card_).subspan(at, std::min(sp::kCardPartSize, card_.size() - at)));
                session_.send_spectate(Rv::HostCard, w.data);
                card_at_ = now;
                break;
            }
        }
    }
    if (Bytes b = encode_note(note); !note.cars.empty() && b.size() <= sp::kMaxNote && ((b != note_ && now - noted_ >= 100) || now - noted_ >= 2000)) {
        note_ = std::move(b), noted_ = now;
        session_.send_spectate(Rv::HostNote, note_);
    }
    if (now - fed_ < (states.size() >= 9 ? 200 : 100)) return;
    sp::FeedPacker pack{Writer{}};
    for (const CarSnapshot& s : states) {
        const int bit = sp::car_bit(s.player);
        if (bit < 0 || (seen_ >> bit & 1)) continue; // (passes the relay anyway)
        const auto [last, first] = ticks_.try_emplace(s.player, s.tick);
        if (!first && last->second == s.tick) continue;
        last->second = s.tick;
        pack.add(s);
    }
    for (const Bytes& body : pack.take()) session_.send_spectate(Rv::FeedUp, body), fed_ = now;
}

// ---- The spectator.

namespace {
std::optional<WatchRequest>& watch_request() {
    static std::optional<WatchRequest> r;
    return r;
}
} // namespace

void request_watch(WatchRequest r) { watch_request() = std::move(r); }
std::optional<WatchRequest> take_watch_request() { return std::exchange(watch_request(), std::nullopt); }

bool is_watch_link(std::string_view link) {
    const size_t q = link.find('?');
    if (q == std::string_view::npos) return false;
    std::string_view query = link.substr(q + 1);
    query = query.substr(0, query.find('#'));
    while (!query.empty()) {
        const size_t amp = query.find('&');
        if (query.substr(0, amp) == "watch=1") return true;
        if (amp == std::string_view::npos) break;
        query.remove_prefix(amp + 1);
    }
    return false;
}

void Spectator::fail(std::string why) {
    LOG_INFO("Watch: %s", why.c_str());
    error_ = std::move(why), state_ = State::Failed;
    socket_.close();
}

bool Spectator::open(const std::string& server, const std::string& code, std::string* error) {
    close();
    const std::string c = rv::normalize_code(code);
    std::string why;
    if (!rv::valid_code(c)) why = "a lobby's code is 8 letters and digits";
    else if (rv::resolve(server, rv::kDefaultRelayPort, server_, &why)) socket_.open_for(server_, &why);
    if (!socket_.is_open()) {
        fail(why.empty() ? "the server's address was not found" : why);
        if (error) *error = error_;
        return false;
    }
    socket_.set_buffers(256 * 1024); // (a race's loading leaves it unread for a while)
    code_ = c, error_.clear(), state_ = State::Asking;
    opened_ = heard_ = rv::now_ms();
    answered_ = false;
    LOG_INFO("Watch: asking %s for %s", server.c_str(), code_.c_str());
    return true;
}

void Spectator::close() {
    if (socket_.is_open()) ask(Rv::Unwatch);
    socket_.close();
    state_ = State::Failed, cookie_ = 0, bytes_ = 0, asked_ = card_asked_ = -1e18;
    watch_ = sp::WatchState::Waiting, spectators_ = 0, round_ = 0, card_id_ = 0;
    parts_.clear(), card_.reset(), note_.reset(), states_.clear();
    restart_clock();
}

void Spectator::ask(Rv type) {
    Writer w = rv::rv_request(type, cookie_, this_version());
    w.str(code_);
    if (type == Rv::CardGet) {
        u64 missing = 0;
        for (size_t i = 0; i < parts_.size(); ++i)
            if (parts_[i].empty()) missing |= u64(1) << i;
        w.u32_(card_id_), rv::put_u64(w, missing);
    }
    rv::put_game_tag(w, game_tag());
    rv::rv_pad(w);
    socket_.send_to(server_, w.data);
}

void Spectator::poll() {
    if (state_ == State::Failed) return;
    const double now = rv::now_ms();
    u8 buf[2048];
    rv::Address from;
    while (socket_.is_open())
        if (const size_t n = socket_.recv_from(from, buf, sizeof buf)) {
            if (from == server_) bytes_ += n, take(ByteSpan(buf, n), now);
        } else break;
    if (state_ == State::Failed) return;
    if (!answered_ && now - opened_ > kSilentMs) return fail("The relay server did not answer. It may not offer spectating yet.");
    if (answered_ && now - heard_ > kLostMs) return fail("The connection to the relay server was lost.");
    if (now - asked_ >= (answered_ ? kWatchEvery : kFirstEvery)) asked_ = now, ask(Rv::Watch);
    if (state_ == State::Loading && card_id_ && now - card_asked_ >= 400) card_asked_ = now, ask(Rv::CardGet);
}

void Spectator::take(ByteSpan data, double now) {
    Rv type;
    Reader r(data);
    if (rv::rv_version(data) != rv::kRendezvousVersion || !rv::rv_parse(data, type, r)) return;
    heard_ = now;
    switch (type) {
    case Rv::Challenge: {
        r.u8_();
        const u64 c = rv::get_u64(r);
        if (r.ok() && c != cookie_) cookie_ = c, asked_ = card_asked_ = -1e18;
        return;
    }
    case Rv::Error: {
        const u8 code = r.u8_();
        const std::string text = r.str();
        if (!r.ok()) return;
        if (code == u8(rv::RvError::Busy) && answered_) return; // (asked again in its time)
        if (code == u8(rv::RvError::UpdateRequired)) return fail("Update the game to watch online races.");
        return fail(text.empty() ? "The relay server refused." : text);
    }
    case Rv::WatchInfo: {
        const u8 s = r.u8_();
        const u16 spectators = r.u16_(), round = r.u16_();
        const u32 card = r.u32_();
        const u8 parts = r.u8_();
        if (!r.ok() || s > u8(sp::WatchState::Full)) return;
        // (a lobby just made: its host's first word of spectators may still be on its way)
        if (!answered_ && s == u8(sp::WatchState::NotAllowed) && now - opened_ < kNewLobbyMs) return;
        answered_ = true;
        watch_ = sp::WatchState(s), spectators_ = spectators;
        if (watch_ == sp::WatchState::NotAllowed) return fail("The host does not allow spectators.");
        if (watch_ == sp::WatchState::NoSession) return fail("The lobby is closed.");
        if (watch_ == sp::WatchState::Full) return fail("Too many people are watching this race.");
        if (round != round_ || watch_ != sp::WatchState::Racing) {
            round_ = round, card_id_ = 0;
            parts_.clear(), card_.reset(), note_.reset(), states_.clear();
            restart_clock();
        }
        if (watch_ != sp::WatchState::Racing) {
            state_ = State::Waiting;
            return;
        }
        if (card && card != card_id_ && parts && parts <= sp::kMaxCardParts) card_id_ = card, parts_.assign(parts, {}), card_.reset(), card_asked_ = -1e18;
        state_ = card_ ? State::Ready : State::Loading;
        return;
    }
    case Rv::CardPart: {
        const u32 card = r.u32_();
        const u8 part = r.u8_(), parts = r.u8_();
        const ByteSpan b = r.bytes(r.remaining());
        if (!r.ok() || card != card_id_ || parts != parts_.size() || part >= parts_.size() || card_) return;
        parts_[part].assign(b.begin(), b.end());
        if (std::any_of(parts_.begin(), parts_.end(), [](const Bytes& p) { return p.empty(); })) return;
        Bytes whole;
        for (const Bytes& p : parts_) whole.insert(whole.end(), p.begin(), p.end());
        if (net::card_id(whole) != card_id_) { // (parts of two races: all again)
            parts_.assign(parts_.size(), {});
            return;
        }
        card_ = decode_card(whole);
        if (!card_) return fail("This race cannot be watched with this version of the game.");
        LOG_INFO("Watch: %s: %zu cars at %s, %d laps", card_->lobby.c_str(), card_->cars.size(), card_->course.c_str(), card_->rules.laps);
        state_ = State::Ready;
        return;
    }
    case Rv::Note:
        if (std::optional<WatchNote> n = decode_note(r.bytes(r.remaining())); n && n->round == round_) note_ = std::move(n);
        return;
    case Rv::Feed:
        for (const CarSnapshot& s : sp::read_feed(r)) {
            std::deque<CarSnapshot>& q = states_[s.player];
            if (!q.empty() && s.clock <= q.back().clock) continue;
            q.push_back(s);
            if (q.size() > kKept) q.pop_front();
            const double zero = now - double(s.clock) / 3;
            if (first_sample_ < 0) first_sample_ = now;
            while (!samples_.empty() && samples_.back().zero >= zero) samples_.pop_back();
            samples_.push_back({now, zero});
            while (now - samples_.front().at > kClockWindow) samples_.pop_front();
        }
        return;
    default: return;
    }
}

std::string Spectator::ended(u16 round) const {
    if (state_ == State::Failed) return error_.empty() ? "The connection was lost." : error_;
    if (watch_ != sp::WatchState::Racing || round_ != round) return "The race is over.";
    return {};
}

void Spectator::restart_clock() { samples_.clear(), first_sample_ = -1; }

std::optional<double> Spectator::race_zero(double least_ms) const {
    if (samples_.empty() || samples_.back().at - first_sample_ < least_ms) return std::nullopt;
    return samples_.front().zero;
}

std::vector<CarSnapshot> Spectator::take_states(u8 id, s64 clock) {
    std::vector<CarSnapshot> out;
    const auto it = states_.find(id);
    if (it == states_.end()) return out;
    while (!it->second.empty() && s64(it->second.front().clock) <= clock) out.push_back(it->second.front()), it->second.pop_front();
    return out;
}

} // namespace gt4r::net
