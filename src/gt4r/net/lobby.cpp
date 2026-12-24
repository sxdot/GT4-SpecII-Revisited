#include "gt4r/net/lobby.h"

#include "gt4r/net/identity.h"

#include "base/log.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gt4r::net {

namespace {

constexpr u8 kRecordVersion = 1;
constexpr size_t kMaxRecord = 1024; // (Session::set_car_info's limit)
constexpr size_t kLobbyNameMax = 32; // (the lobby list's, relay_directory.cpp)
const Member kNobody{};

} // namespace

std::string limits_problem(const CarBuilder& builder, const CarChoice& c, const LobbyLimits& limits, float unit, const std::string& unit_name) {
    if (c.garage && !limits.garage_cars) return "this race is for cars as sold";
    if (const std::string why = builder.problem(c); !why.empty()) return why;
    if (limits.max_power) {
        const int ps = builder.power(c);
        auto text = [&](int v) { return std::to_string(int(std::lround(float(v) * unit))) + " " + unit_name; }; // rounded, as the rules row shows it (173 HP, not 172)
        // Less or equal (<=): a car exactly at the limit races.
        if (ps > int(limits.max_power)) return "the car has " + text(ps) + ": the host's limit is " + text(limits.max_power);
    }
    if ((limits.tires & kAllTires) != kAllTires) {
        for (int k : builder.tires(c))
            if (k >= 0 && !((limits.tires >> k) & 1)) return "the host does not allow its tires";
    }
    return {};
}

bool Member::operator==(const Member& o) const {
    return encode_member(*this, true) == encode_member(o, true);
}

std::string clean_chat_text(const std::string& text) {
    std::string out;
    bool space = true; // (leading spaces dropped, runs of them one)
    for (size_t i = 0; i < text.size();) {
        const u8 c = u8(text[i]);
        if (c < 0x80) {
            ++i;
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                if (!space) out += ' ', space = true;
                continue;
            }
            if (c < 32 || c == 127) continue; // control characters never reach the screen
            out += char(c), space = false;
        } else { // a UTF-8 sequence whole, or not at all
            const size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
            if (n == 1 || i + n > text.size()) { ++i; continue; }
            bool whole = true;
            for (size_t k = 1; k < n; ++k) whole = whole && (u8(text[i + k]) & 0xC0) == 0x80;
            if (!whole) { ++i; continue; }
            if (out.size() + n > kChatMaxText) break;
            out.append(text, i, n), i += n, space = false;
        }
        if (out.size() >= kChatMaxText) break;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    if (out.size() > kChatMaxText) out.resize(kChatMaxText);
    return out;
}

Bytes encode_member(const Member& m, bool host) {
    gt3r::net::Writer w;
    w.u8_(kRecordVersion);
    for (const std::string* s : {&m.account, &m.style, &m.target, &m.course, &m.car}) w.str(s->substr(0, 0x3F));
    w.u8_(m.paint);
    w.u8_(u8(m.sequence)), w.u8_(u8(m.client_count)), w.u32_(m.time), w.u8_(u8(m.ready_to_race));
    for (u32 v : m.entry) w.u32_(v);
    w.u16_(m.sync), w.u16_(m.ended);
    w.u8_(u8((host ? 1 : 0) | (m.choice ? 2 : 0) | (m.closed ? 4 : 0)));
    if (host) {
        w.u16_(m.round);
        w.u8_(u8(m.rules.laps)), w.u8_(m.rules.tire_wear ? 1 : 0), w.u8_(u8(m.rules.handicap)), w.u8_(u8(m.rules.boost)), w.u8_(u8(m.rules.penalty)),
            w.u8_(u8(m.rules.heavy)), w.u16_(u16(m.rules.ghost_ping_ms));
        w.u16_(m.limits.max_power), w.u8_(u8((m.limits.garage_cars ? 1 : 0) | (m.limits.any_car ? 2 : 0) | (m.limits.no_nitrous ? 4 : 0)));
    }
    if (m.choice) write_choice(w, *m.choice);
    // The Spec II disc after the car, before the rest: u8 'S', u8 the disc.
    if (m.disc != SpecIIDisc::None) w.u8_('S'), w.u8_(u8(m.disc));
    // The host's tire rule after the rest (a reader that knows none stops before it): u8 'T', u16 the kinds allowed.
    if (host && m.limits.tires != kAllTires) w.u8_('T'), w.u16_(m.limits.tires);
    // The host's CPU tires rule (ours), the same way: u8 'U', u8 the kind.
    if (host && m.limits.cpu_tire >= 0 && m.limits.cpu_tire < kTireKinds) w.u8_('U'), w.u8_(u8(m.limits.cpu_tire));
    // Preserve the existing host record byte-for-byte at the default cap. Older builds read the
    // end of the record as-is; only a non-default cap needs the optional extension.
    const int player_limit = std::clamp(m.player_limit, 2, kMaxLobbyPlayers);
    if (host && player_limit != kMaxLobbyPlayers) {
        // 'P' straight after the car would be read as the car's mod package (also 'P'): with no
        // disc or tire extension before it, a disc extension of None goes first as a guard.
        if (m.disc == SpecIIDisc::None && m.limits.tires == kAllTires) w.u8_('S'), w.u8_(u8(SpecIIDisc::None));
        w.u8_('P'), w.u8_(u8(player_limit));
    }
    // Chat last of all (a reader that knows none stops before it): u8 'C', u8 the count, then
    // per message u16 its sequence, u8 its length, its bytes. Only the newest that fit the
    // record's 1 KB ride; a big garage-car record drops the oldest chat first.
    // The lobby's name after everything (a reader that knows none stops before it, its chat read): u8 'L', str.
    const std::string lobby_name = host ? m.lobby_name.substr(0, kLobbyNameMax) : std::string();
    const size_t name_size = lobby_name.empty() ? 0 : 2 + lobby_name.size();
    if (!m.chat.empty()) {
        size_t first = m.chat.size() > kChatTail ? m.chat.size() - kChatTail : 0;
        auto ext_size = [&] {
            size_t n = 2;
            for (size_t i = first; i < m.chat.size(); ++i) n += 3 + std::min(m.chat[i].text.size(), kChatMaxText);
            return n;
        };
        while (first < m.chat.size() && w.data.size() + ext_size() + name_size > kMaxRecord) ++first;
        if (first < m.chat.size()) {
            w.u8_('C'), w.u8_(u8(m.chat.size() - first));
            for (size_t i = first; i < m.chat.size(); ++i) {
                const std::string text = clean_chat_text(m.chat[i].text);
                w.u16_(m.chat[i].sequence), w.u8_(u8(text.size()));
                w.bytes(ByteSpan(reinterpret_cast<const u8*>(text.data()), text.size()));
            }
        }
    }
    if (!lobby_name.empty() && w.data.size() + name_size <= kMaxRecord) w.u8_('L'), w.str(lobby_name);
    return w.data;
}

std::optional<Member> decode_member(ByteSpan data) {
    gt3r::net::Reader r(data);
    if (r.u8_() != kRecordVersion) return std::nullopt;
    Member m;
    for (std::string* s : {&m.account, &m.style, &m.target, &m.course, &m.car}) {
        *s = r.str();
        if (s->size() >= 0x40) return std::nullopt;
    }
    m.paint = r.u8_();
    m.sequence = r.u8_(), m.client_count = r.u8_(), m.time = r.u32_(), m.ready_to_race = r.u8_();
    for (u32& v : m.entry) v = r.u32_();
    m.sync = r.u16_(), m.ended = r.u16_();
    const u8 flags = r.u8_();
    m.closed = flags & 4;
    if (flags & 1) {
        m.round = r.u16_();
        m.rules.laps = std::clamp<int>(r.u8_(), 1, 99), m.rules.tire_wear = r.u8_() != 0;
        m.rules.handicap = gt3r::s8(r.u8_()), m.rules.boost = r.u8_(), m.rules.penalty = r.u8_(), m.rules.heavy = r.u8_(), m.rules.ghost_ping_ms = r.u16_();
        m.limits.max_power = r.u16_();
        const u8 l = r.u8_();
        m.limits.garage_cars = l & 1, m.limits.any_car = l & 2, m.limits.no_nitrous = l & 4;
    }
    u8 next = 0;
    if (flags & 2) {
        CarChoice c;
        if (!read_choice(r, c, &next)) return std::nullopt;
        m.choice = c;
    } else if (r.ok() && r.remaining() > 0) {
        next = r.u8_();
    }
    // The optional extensions, in the order they are written. One this reader does not know
    // (or a host's on a guest's record) ends the reading: the rest is simply not for it, which
    // is what lets an older build read a newer record.
    while (next) {
        if (next == 'S') {
            const u8 disc = r.u8_();
            m.disc = disc <= u8(SpecIIDisc::PspCars) ? SpecIIDisc(disc) : SpecIIDisc::None;
        } else if (next == 'T' && (flags & 1)) {
            m.limits.tires = u16(r.u16_() & kAllTires);
        } else if (next == 'U' && (flags & 1)) {
            const int kind = r.u8_();
            m.limits.cpu_tire = kind < kTireKinds ? kind : -1;
        } else if (next == 'P' && (flags & 1)) {
            m.player_limit = std::clamp<int>(r.u8_(), 2, kMaxLobbyPlayers);
        } else if (next == 'C') {
            const int count = r.u8_();
            if (count > 8) return std::nullopt;
            for (int i = 0; i < count; ++i) {
                ChatLine line;
                line.sequence = r.u16_();
                const size_t len = r.u8_();
                if (len > kChatMaxText) return std::nullopt;
                const ByteSpan bytes = r.bytes(len);
                if (!r.ok()) return std::nullopt;
                line.text = clean_chat_text(std::string(bytes.begin(), bytes.end()));
                if (!line.text.empty() && m.chat.size() < kChatTail) m.chat.push_back(std::move(line));
            }
        } else if (next == 'L' && (flags & 1)) {
            m.lobby_name = clean_chat_text(r.str()).substr(0, kLobbyNameMax);
        } else break;
        next = r.ok() && r.remaining() ? r.u8_() : 0;
    }
    if (!r.ok()) return std::nullopt;
    return m;
}

Lobby::Lobby() : Lobby(gt3r::net::online()) {}
Lobby::Lobby(gt3r::net::Session& session) : session_(session) {}

Lobby& lobby() {
    static Lobby l;
    return l;
}

void Lobby::begin(const std::string& account) {
    mine_ = Member{};
    mine_.account = account, mine_.disc = our_disc;
    members_.clear(), seen_.clear(), problems_.clear(), packages_.clear(), from_server_.clear();
    chat_history_.clear(), chat_seen_.clear(), chat_sent_.clear();
    chat_sequence_ = u16(session_.now() / 1000.0) | 1; // (not 0, and not where a last visit left it)
    ++chat_version_;
    next_round_ = 0;
    wanted_.reset(), race_.reset();
    error_.clear();
    closed_ = alone_ = racing_ = loading_ = false;
    begun_ = true;
    ++version_;
    publish();
}

void Lobby::end() {
    if (session_.active()) session_.close();
    members_.clear(), seen_.clear(), from_server_.clear();
    chat_history_.clear(), chat_seen_.clear(), chat_sent_.clear();
    ++chat_version_;
    wanted_.reset(), race_.reset();
    begun_ = closed_ = alone_ = racing_ = loading_ = false;
    mine_ = Member{};
}

void Lobby::publish() {
    if (!active() || !begun_) return;
    const Bytes b = encode_member(mine_, session_.is_host());
    if (b.size() > kMaxRecord) return;
    const u8 id = u8(session_.my_id());
    if (const auto it = seen_.find(id); it != seen_.end() && it->second == b) return;
    seen_[id] = b;
    members_[id] = mine_;
    session_.set_car_info(b);
    ++version_;
}

void Lobby::change(const std::function<void(Member&)>& f) {
    f(mine_);
    if (mine_.choice && describe_car) describe_car(*mine_.choice);
    publish();
}

void Lobby::set_cpu_cars(std::vector<CarChoice> cars) {
    if (!host()) return;
    if (cars.size() > size_t(gt3r::net::kMaxCpuCars)) cars.resize(size_t(gt3r::net::kMaxCpuCars));
    cpu_cars_ = std::move(cars);
    // (ours: a CPU car that is a mod car travels as a player's does, its package offered by the host)
    if (describe_car)
        for (CarChoice& c : cpu_cars_) describe_car(c);
    gt3r::net::Settings settings = session_.settings();
    settings.cpu.clear();
    settings.cpu.reserve(cpu_cars_.size());
    for (size_t i = 0; i < cpu_cars_.size(); ++i) {
        const CarChoice& choice = cpu_cars_[i];
        gt3r::net::Settings::CpuCar cpu;
        cpu.paint = choice.paint;
        settings.cpu.push_back(cpu);
        Member member;
        member.account = "CPU " + std::to_string(i + 1);
        member.choice = choice;
        session_.set_cpu_car_info(int(i), encode_member(member, false));
    }
    settings.cpu_place = 0;
    session_.set_settings(settings);
}

// The mod cars of others this disc lacks: their packages asked of the mod server, else of their owners, once each.
void Lobby::fetch_packages() {
    if (!wants_package || !on_package) return;
    for (const auto& [id, m] : members_) {
        if (int(id) == session_.my_id() || !m.choice || m.choice->package.empty() || packages_.count(m.choice->package)) continue;
        if (!wants_package(*m.choice)) continue;
        packages_[m.choice->package] = "";
        if (server.empty()) session_.request_package(m.choice->package, id);
        else from_server_[m.choice->package] = std::make_unique<ServerPackage>(server, m.choice->package, m.choice->package_size);
    }
    // (ours) The host's CPU cars that are mod cars this disc lacks: the same way, their owner the host.
    if (host() || count() < 1) return;
    for (const CarChoice& c : remote_cpu_cars()) {
        if (c.package.empty() || packages_.count(c.package) || !wants_package(c)) continue;
        packages_[c.package] = "";
        if (server.empty()) session_.request_package(c.package, id_of(0));
        else from_server_[c.package] = std::make_unique<ServerPackage>(server, c.package, c.package_size);
    }
}

std::vector<CarChoice> Lobby::remote_cpu_cars() const {
    std::vector<CarChoice> cars;
    const size_t n = session_.settings().cpu.size();
    for (size_t i = 0; i < n; ++i) {
        const Bytes* info = session_.car_info(u8(gt3r::net::kCpuId + int(i)));
        const std::optional<Member> m = info ? decode_member(*info) : std::nullopt;
        cars.push_back(m && m->choice ? *m->choice : CarChoice{});
    }
    return cars;
}

std::string Lobby::remote_cpu_problem() {
    if (host()) return {};
    const std::vector<CarChoice> cars = remote_cpu_cars();
    for (size_t i = 0; i < cars.size(); ++i) {
        const CarChoice& c = cars[i];
        if (c.label.empty()) continue;
        const std::string who = "CPU " + std::to_string(i + 1) + "'s car: ";
        if (const auto p = packages_.find(c.package); !c.package.empty() && p != packages_.end()) {
            if (!p->second.empty()) return who + p->second;
            const auto coming = [&](u32 received, u32 total) {
                return who + "its files are on their way (" + std::to_string(received / 1024) + " of " + std::to_string(std::max<u32>(total, 1) / 1024) + " KB)";
            };
            if (const auto s = from_server_.find(p->first); s != from_server_.end()) return coming(s->second->received(), c.package_size);
            if (const gt3r::net::Session::Download* d = session_.download(p->first); d && !d->done) return coming(d->received, d->total);
        }
        // (built as it races, by no player's rules: only whether this machine has the car)
        if (check_car) {
            gt3r::net::Writer w;
            write_choice(w, c);
            w.u8_(0xC0); // (apart from the players' cars' checks under the host's rules)
            auto it = problems_.find(w.data);
            if (it == problems_.end()) {
                if (problems_.size() > 64) problems_.clear();
                it = problems_.emplace(w.data, check_car(c, LobbyLimits{})).first;
            }
            if (!it->second.empty()) return who + it->second;
        }
    }
    return {};
}

void Lobby::take_from_server() {
    for (auto it = from_server_.begin(); it != from_server_.end();) {
        if (it->second->state() == ServerPackage::State::Coming) {
            ++it;
            continue;
        }
        const std::string hash = it->first;
        const std::unique_ptr<ServerPackage> p = std::move(it->second);
        it = from_server_.erase(it);
        if (p->state() == ServerPackage::State::Done) {
            LOG_INFO("Online: package %s came from %s", hash.c_str(), server.c_str());
            package_came(hash, p->take());
            continue;
        }
        LOG_INFO("Online: package %s not from %s (%s): asked of its owner", hash.c_str(), server.c_str(), p->error().c_str());
        const auto owner = std::find_if(members_.begin(), members_.end(), [&](const auto& m) {
            return int(m.first) != session_.my_id() && m.second.choice && m.second.choice->package == hash;
        });
        bool cpu = false;
        if (owner == members_.end() && !host())
            for (const CarChoice& c : remote_cpu_cars()) cpu = cpu || c.package == hash;
        if (owner != members_.end()) session_.request_package(hash, owner->first);
        else if (cpu) session_.request_package(hash, id_of(0)); // (a CPU car's: the host has it)
        else packages_.erase(hash); // (nobody drives it any more: asked for anew when someone does)
    }
}

void Lobby::package_came(const std::string& hash, Bytes blob) {
    problems_.clear();
    ++version_;
    for (const auto& [id, m] : members_)
        if (int(id) != session_.my_id() && m.choice && m.choice->package == hash) {
            const gt3r::net::Player* p = session_.player(id);
            // (a copy: what is installed may set the lobby's functions, and the record with them, anew)
            const CarChoice car = *m.choice;
            const std::string from = m.account.empty() && p ? p->name : m.account;
            packages_[hash] = on_package ? on_package(hash, std::move(blob), car, from) : "";
            return;
        }
    if (!host())
        for (const CarChoice& c : remote_cpu_cars())
            if (c.package == hash) {
                const CarChoice car = c;
                packages_[hash] = on_package ? on_package(hash, std::move(blob), car, name(0)) : "";
                return;
            }
    packages_.erase(hash);
}

void Lobby::poll() {
    if (!begun_ || racing_) return;
    if (session_.active()) session_.poll();
    while (const std::optional<gt3r::net::Event> e = session_.next_event()) on_event(*e);
    if (!session_.active()) {
        if (!closed_) closed_ = true;
        return;
    }
    publish(); // (a guest's record goes out once the host accepted it)
    refresh();
    // A guest enters the barrier as it joins, before the host's record (its round) has come: joining a session past its
    // first race, it takes the host's round once that record is here, or the host would wait for it forever.
    if (!host() && heard(0) && mine_.sync > 0 && mine_.sync < round()) change([r = round()](Member& m) { m.sync = r; });
    fetch_packages();
    if (!loading_) take_from_server();
    if (!host()) return;
    // The host: no more players than the pages hold, none while the menus of this round are over.
    while (count() > host_member().player_limit) {
        const u8 id = session_.players().back().id;
        session_.kick(id, "the host's player limit is full");
        if (session_.players().size() && session_.players().back().id == id) break; // (goes with its connection)
    }
    if (count() >= 2) alone_ = false;
    else if (mine_.sequence >= 3 && session_.in_lobby() && mine_.sync >= 1) alone_ = true;
    if (wanted_ && !loading_ && session_.in_lobby() && waiting_for().empty()) {
        gt3r::net::Settings s = session_.settings();
        s.course = *wanted_, s.laps = mine_.rules.laps, s.tire_wear = mine_.rules.tire_wear, s.ghost_ping_ms = u16(mine_.rules.ghost_ping_ms);
        session_.set_settings(s);
        session_.load();
        loading_ = true;
    }
}

void Lobby::refresh() {
    for (const gt3r::net::Player& p : session_.players()) {
        if (int(p.id) == session_.my_id()) continue;
        const Bytes* info = session_.car_info(p.id);
        if (!info || seen_[p.id] == *info) continue;
        seen_[p.id] = *info;
        if (std::optional<Member> m = decode_member(*info)) {
            take_chat(p.id, *m);
            members_[p.id] = std::move(*m);
        } else members_.erase(p.id);
        ++version_;
    }
}

void Lobby::take_chat(u8 id, const Member& m) {
    for (const ChatLine& line : m.chat) {
        if (!chat_seen_.insert(u32(id) << 16 | line.sequence).second) continue;
        std::string sender = m.account;
        if (sender.empty())
            if (const gt3r::net::Player* p = session_.player(id)) sender = p->name;
        chat_history_.push_back({id, sender.empty() ? "Player" : sender, line.text, false});
        while (chat_history_.size() > kChatHistory) chat_history_.pop_front();
        ++chat_version_;
    }
    if (chat_seen_.size() > 1024) chat_seen_.clear(); // (sequences are per visit; this only bounds it)
}

bool Lobby::send_chat(const std::string& text) {
    const std::string clean = clean_chat_text(text);
    if (clean.empty() || !begun_ || !active()) return false;
    const double now = session_.now();
    while (!chat_sent_.empty() && now - chat_sent_.front() > 5000) chat_sent_.pop_front();
    if (chat_sent_.size() >= 6) return false; // flood limit: six messages in five seconds
    chat_sent_.push_back(now);
    if (++chat_sequence_ == 0) ++chat_sequence_;
    const u16 sequence = chat_sequence_;
    change([&](Member& m) {
        m.chat.push_back({sequence, clean});
        while (m.chat.size() > kChatTail) m.chat.erase(m.chat.begin());
    });
    const u8 id = u8(session_.my_id());
    chat_seen_.insert(u32(id) << 16 | sequence);
    chat_history_.push_back({id, name(my_index()), clean, true});
    while (chat_history_.size() > kChatHistory) chat_history_.pop_front();
    ++chat_version_;
    return true;
}

void Lobby::on_event(const gt3r::net::Event& e) {
    using K = gt3r::net::Event::Kind;
    switch (e.kind) {
    case K::Joined:
        ++version_;
        publish();
        break;
    case K::Rejected:
    case K::Disconnected:
        error_ = refusal_text(e.text.empty() ? std::string("The connection was lost.") : e.text, session_.update_required().has_value());
        closed_ = true;
        break;
    case K::Roster: {
        // Players gone: their records too.
        for (auto it = members_.begin(); it != members_.end();) {
            if (session_.player(it->first)) ++it;
            else seen_.erase(it->first), it = members_.erase(it);
        }
        ++version_;
        break;
    }
    case K::Queue: // the relay has no free links: still in the lobby
        error_ = refusal_text(e.text, session_.update_required().has_value());
        loading_ = false;
        break;
    case K::Load: {
        refresh();
        OnlineRace race;
        bool ours = false; // our car is in the race's grid
        race.course = e.course;
        race.rules = host_member().rules;
        race.round = round();
        if (e.laps > 0) race.rules.laps = e.laps;
        // The host's No nitrous rule: every car's nitrous strength 0 (no share of the output, no meter), on every machine alike.
        const bool no_nitrous = host_member().limits.no_nitrous;
        auto rule = [no_nitrous](RaceCar& car) {
            if (no_nitrous && car.equipment) car.equipment->set_b(u32(sim::Equipment::NosSetting), 0);
        };
        for (u8 id : e.grid) {
            if (gt3r::net::is_cpu_id(id)) {
                const int index = int(id - gt3r::net::kCpuId);
                const Bytes* info = session_.car_info(id);
                const std::optional<Member> member = info ? decode_member(*info) : std::nullopt;
                if (!member || !member->choice) {
                    LOG_WARN("Online: CPU car %d has no car", index + 1);
                    continue;
                }
                const CarChoice& choice = *member->choice;
                RaceCar car;
                car.id = id;
                car.player = "CPU " + std::to_string(index + 1);
                car.label = choice.label, car.paint = choice.paint;
                if (choice.garage) car.condition = choice.condition, car.equipment = choice.equipment;
                if (build_car) car.equipment = build_car(choice, race.course);
                car.automatic = choice.automatic, car.asm_on = choice.asm_on, car.tcs_on = choice.tcs_on;
                car.wheel_aid = choice.wheel_aid, car.driver = choice.driver, car.digest = choice.digest;
                car.cpu = true, car.local_cpu = session_.is_host();
                rule(car);
                race.cars.push_back(std::move(car));
                continue;
            }
            const auto it = members_.find(id);
            if (it == members_.end() || !it->second.choice) {
                LOG_WARN("Online: player %u has no car", unsigned(id));
                continue;
            }
            const CarChoice& c = *it->second.choice;
            RaceCar car;
            car.id = id;
            for (int i = 0; i < count(); ++i)
                if (id_of(i) == id) car.player = name(i);
            car.label = c.label, car.paint = c.paint;
            if (c.garage) car.condition = c.condition, car.equipment = c.equipment;
            if (build_car) car.equipment = build_car(c, race.course);
            car.automatic = c.automatic, car.asm_on = c.asm_on, car.tcs_on = c.tcs_on, car.wheel_aid = c.wheel_aid, car.driver = c.driver;
            car.digest = c.digest;
            rule(car);
            if (int(id) == session_.my_id()) race.ours = int(race.cars.size()), ours = true;
            race.cars.push_back(std::move(car));
        }
        // A player the host's race left out (not ready when it started) waits in the lobby: taking the race anyway put
        // them in car 0, the host's, driving it on their own screen.
        if (!ours && !session_.is_host()) {
            LOG_INFO("Online: lobby: a race started without us (%zu cars); waiting in the lobby for the next", race.cars.size());
            left_out_ = true, loading_ = false;
            ++version_;
            break;
        }
        race_ = std::move(race);
        break;
    }
    case K::PackageDone:
    case K::PackageFailed: {
        if (e.kind == K::PackageFailed) packages_[e.text] = "its files did not come: " + e.course;
        else if (std::optional<Bytes> blob = session_.take_package(e.text)) package_came(e.text, std::move(*blob));
        problems_.clear();
        ++version_;
        break;
    }
    case K::Lobby: // (the host went back before our race began)
        loading_ = false;
        race_.reset();
        break;
    default: break;
    }
    if (observe) observe(e);
}

std::string Lobby::take_error() { return std::exchange(error_, {}); }

int Lobby::my_index() const {
    const auto& p = session_.players();
    for (size_t i = 0; i < p.size(); ++i)
        if (int(p[i].id) == session_.my_id()) return int(i);
    return 0;
}

u8 Lobby::id_of(int index) const {
    const auto& p = session_.players();
    return index >= 0 && size_t(index) < p.size() ? p[size_t(index)].id : u8(0xFF);
}

const Member& Lobby::member(int index) const {
    const auto it = members_.find(id_of(index));
    return it == members_.end() ? kNobody : it->second;
}

std::string Lobby::name(int index) const {
    auto own = [this](int i) {
        const Member& m = member(i);
        if (!m.account.empty()) return m.account;
        const gt3r::net::Player* p = session_.player(id_of(i));
        return p ? p->name : std::string();
    };
    // (two players of one name: the second "Player1 (2)")
    const std::string name = own(index);
    int same = 1;
    for (int i = 0; i < index; ++i) same += own(i) == name;
    return same > 1 ? name + " (" + std::to_string(same) + ")" : name;
}

bool Lobby::changed() { return std::exchange(version_seen_, version_) != version_; }

u32 Lobby::game_time() const { return active() ? u32(std::llround(std::fmod(session_.now() + session_.clock_offset_ms(), 4294967296.0))) : 0; }

bool Lobby::all_connected() const {
    u32 time = 0;
    int wanted = 0;
    for (int i = 0; i < count(); ++i) {
        const u8 id = id_of(i);
        if (!members_.count(id)) return false; // (0x1F74B4: a record not there yet)
        time = std::max(time, member(i).time), wanted = std::max(wanted, member(i).client_count);
    }
    return wanted > 0 && wanted <= count() && s32(game_time() - time) > 0;
}

int Lobby::style_count(const std::string& style) const {
    int n = 0;
    for (int i = 0; i < count(); ++i) n += member(i).style == style;
    return n;
}

bool Lobby::menus_ended() const {
    for (int i = 0; i < count(); ++i)
        if (member(i).ended && member(i).ended == round()) return true;
    return false;
}

void Lobby::enter_sync() {
    wanted_.reset();
    loading_ = false;
    const u16 entered = std::max(round(), next_round_);
    change([entered](Member& m) {
        m.sync = entered;
        m.sequence = std::min(m.sequence, 2);
        m.ready_to_race = 0;
        m.choice.reset();
    });
}

bool Lobby::synced() const {
    if (!active()) return true; // (0x1F75D4: an error answers yes)
    for (int i = 0; i < count(); ++i) {
        // (a player who is still on the way in, its record not here or its menus not begun, holds nobody)
        if (member(i).sync < mine_.sync && member(i).sync > 0) return false;
    }
    return true;
}

bool Lobby::heard(int index) const { return members_.count(id_of(index)) != 0; }

bool Lobby::discs_mixed() const {
    bool plain = mine_.disc == SpecIIDisc::Plain, patched = mine_.disc == SpecIIDisc::PspCars;
    for (int i = 0; i < count(); ++i) {
        const SpecIIDisc d = member(i).disc;
        plain = plain || d == SpecIIDisc::Plain, patched = patched || d == SpecIIDisc::PspCars;
    }
    return plain && patched;
}

std::string Lobby::patch_problem(const std::string& label) const {
    if (!psp_patch_car(label) || !discs_mixed()) return {};
    return "only when every player has the PSP cars patch";
}

std::string Lobby::cpu_problem() const {
    for (size_t i = 0; i < cpu_cars_.size(); ++i)
        if (const std::string why = patch_problem(cpu_cars_[i].label); !why.empty()) return "CPU " + std::to_string(i + 1) + "'s car: " + why;
    return {};
}

std::string Lobby::car_problem(int index) {
    const Member& m = member(index);
    if (!m.choice) return {};
    if (std::string why = patch_problem(m.choice->label); !why.empty()) return why;
    if (!check_car) return {};
    if (!(problems_for_ == host_member().limits)) problems_.clear(), problems_for_ = host_member().limits;
    if (const auto p = packages_.find(m.choice->package); !m.choice->package.empty() && p != packages_.end()) {
        if (!p->second.empty()) return p->second;
        const auto coming = [](u32 received, u32 total) {
            return "its files are on their way (" + std::to_string(received / 1024) + " of " + std::to_string(std::max<u32>(total, 1) / 1024) + " KB)";
        };
        if (const auto s = from_server_.find(p->first); s != from_server_.end()) return coming(s->second->received(), m.choice->package_size);
        if (const gt3r::net::Session::Download* d = session_.download(p->first); d && !d->done) return coming(d->received, d->total);
    }
    return choice_problem(*m.choice, host_member().limits);
}

std::string Lobby::choice_problem(const CarChoice& c, const LobbyLimits& limits) {
    if (!check_car) return {};
    if (!(problems_for_ == limits)) problems_.clear(), problems_for_ = limits;
    gt3r::net::Writer w;
    write_choice(w, c);
    const auto it = problems_.find(w.data);
    if (it != problems_.end()) return it->second;
    if (problems_.size() > 64) problems_.clear();
    return problems_[w.data] = check_car(c, limits);
}

std::string Lobby::waiting_for() {
    if (!active()) return "the connection";
    if (count() < 2) return "another player";
    for (int i = 0; i < count(); ++i) {
        const Member& m = member(i);
        if (m.sequence < 8 || !m.choice || m.sync != round()) return name(i);
        if (const std::string why = car_problem(i); !why.empty()) return name(i) + ": " + why;
    }
    return cpu_problem();
}

std::optional<OnlineRace> Lobby::take_race() {
    if (!race_) return std::nullopt;
    racing_ = true;
    LOG_INFO("Online: lobby: the race taken (the race's screen services the session until it ends)");
    next_round_ = u16(round() + 1);
    return std::exchange(race_, std::nullopt);
}

void Lobby::end_race() {
    LOG_INFO("Online: lobby: back from the race (session %s)", session_.active() ? "open" : "closed");
    racing_ = false, loading_ = false;
    wanted_.reset(), race_.reset();
    if (!session_.active()) {
        closed_ = true;
        return;
    }
    if (host()) {
        if (!session_.in_lobby()) session_.lobby();
        change([](Member& m) {
            if (++m.round == 0) m.round = 1;
        });
    }
}

} // namespace gt4r::net
