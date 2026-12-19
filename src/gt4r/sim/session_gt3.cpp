// Gran Turismo 3's vehicle step on Gran Turismo 4's cars (Session::Options::physics Gt3; docs/specs/gt3-physics.md).
//
// The session sets each car up as Gran Turismo 4's (its spec, its pose on the start place, its rolling start), then puts the
// engine's converter's parameter block from the car's spec (core_spec, the engine's 0x1DBFD8) in place of Gran Turismo 4's and
// settles the car on it. Each step then runs the engine's Gran Turismo 3 phases (sim/exact/tick.h) where Gran Turismo 4's own
// routines run under Physics::Gt4, with Gran Turismo 4's road (a wheel's 24-row surface folded to the engine's 16 rows,
// core_surface), its collision step and its distance along the course. Gran Turismo 3's tables are the engine's own
// (program_tables.h: NTSC-U's), so no Gran Turismo 3 disc is needed.

#include "gt4r/sim/session.h"
#include "gt4r/sim/session_internal.h"

#include "gt4r/sim/exact_bridge.h"
#include "gt4r/sim/rules_input.h"
#include "sim/exact/build_math.h"
#include "sim/exact/car_fields.h"
#include "sim/exact/params_build.h"
#include "sim/exact/program_data.h"
#include "sim/exact/program_tables.h"
#include "sim/exact/race_inputs.h"
#include "sim/exact/start.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace gt4r::sim {

namespace ex = gt3r::sim::exact;
using gt3r::ee::F;

namespace {

const F k0 = F::raw(0), kHalf = F::raw(0x3F000000);

// The engine's program data with Gran Turismo 3's own tables (NTSC-U's: the release whose rules the step follows).
std::shared_ptr<const ex::ProgramData> gt3_program_data() {
    using T = ex::ProgramData::Table;
    auto d = std::make_shared<ex::ProgramData>(ex::ProgramData::synthetic(gt3r::sim::Program::NtscU));
    for (int t = 0; t < int(T::Count); ++t) {
        const gt3r::ByteSpan g = ex::gt3_table(T(t), gt3r::sim::Program::NtscU);
        const u32 n = std::min<u32>(u32(g.size()), ex::ProgramData::size(T(t)));
        for (u32 k = 0; k < n; ++k) d->poke(T(t), k, g[k]);
    }
    return d;
}

} // namespace

void Session::gt3_start(std::span<const Entry> entries, u8 category) {
    (void)entries;
    Gt3Step k;
    k.data = gt3_program_data();
    k.race = ex::race_inputs(*k.data, ex::Conductor::SinglePlayer, ex::RaceConfig{}, false, category);
    k.race.class_grip = race_.class_grip;
    gt3_ = std::move(k);
}

// The car on Gran Turismo 3's parameter block: the engine's converter from the car's spec, then the car settled on it where
// Gran Turismo 4's set-up stood it (its wheels' ground as the set-up found it), as the engine's race start settles a car.
void Session::gt3_settle(size_t i, gt3r::sim::exact::Spec& spec, bool moving) {
    ex::Car& c = cars_[i];
    {
        ex::ConvertInputs in;
        in.data = gt3_->data.get();
        in.base = 0x01000000u + 0x2000u * u32(i) + ex::kParams;
        in.control = s32(c.control);
        const std::array<u8, 0x20> b = condition(i);
        std::memcpy(in.condition.data(), b.data(), b.size());
        in.physics_globals();
        ex::ParamImage p{};
        ex::convert_params(spec, in, p);
        ex::Record image{};
        std::copy(p.begin(), p.end(), image.begin() + ex::kParams);
        ex::Car loaded;
        ex::load_image(loaded, image.data());
        c.p = loaded.p;
    }
    c.behaviour = gt3_->data->behaviour();
    ex::body_axes(c);
    ex::hub_offsets(c);
    for (int w = 0; w < 4; ++w) {
        ex::Wheel& wheel = c.w[size_t(w)];
        const size_t a = size_t(w >> 1);
        wheel.surface = u8(core_surface(wheel.surface));
        wheel.load = wheel.peak_force = (a ? c.p.xe58 : c.p.xe54) * kHalf + c.p.susp[a].preload;
        wheel.susp = c.p.susp[a].x_static;
        wheel.steer = ex::wheel_steer_angle(c.p, w, k0);
        wheel.camber = ex::wheel_camber(c.p, w, k0, k0);
        wheel.half_track = ex::hub_half_track(c.behaviour, c.p, w, k0);
    }
    ex::ground_frame(c);
    c.pitch = c.ground_pitch, c.roll = c.ground_roll;
    c.pitch = c.pitch + ex::atan2(c.behaviour, c.p.ride_height[0] - c.p.ride_height[1], c.p.wheelbase);
    ex::body_axes(c);
    c.pos.z = c.ground_pos.z + c.up.z * c.p.cog_height;
    ex::hub_offsets(c);
    c.lag_heading = c.heading, c.lag_pitch = c.pitch;
    if (!moving) ex::standing_start(c);
    ex::tyres_start(c, gt3_->race.prep.wear);
    ex::step_length(c);
    ex::save_previous(c);
    ex::wheel_spin(c);
}

// The ground contact under Gran Turismo 3's step: the engine's query points (the hubs), Gran Turismo 4's road asked from 5 m
// above, each wheel's surface as the engine's row (core_surface) and the engine's bumps on that row.
void Session::gt3_ground_contact(size_t i) {
    ex::Car& c = cars_[i];
    Extra& x = extra_[i];
    const ex::RaceInputs& race = gt3_->race;
    for (size_t k = 0; k < 4; ++k) {
        ex::Wheel& w = c.w[k];
        ex::Ground& g = c.g[k];
        g.x = c.pos.x + w.hub.x, g.h = c.pos.z + w.hub.z, g.z = -(c.pos.y + w.hub.y);
        GroundHit h;
        const F at[3] = {g.x, g.h + F::raw(0x40A00000), g.z};
        const bool hit = ground_->query(at, h);
        session_fill_ground(g, hit, h);
        if (!hit) {
            w.bump = k0;
            continue;
        }
        x.kinds[k] = h.flags;
        x.materials[k] = h.material;
        w.ground0 = g.height, w.ground = g.height;
        w.surface = u8(core_surface(surface_index(h.material, h.flags))), w.x25 = 0, w.surface_flags = g.flags;
        const size_t s = w.surface & 15;
        const F amp = race.bumps.amp[s];
        if (amp == k0) {
            w.bump = k0;
            continue;
        }
        F b = ex::bump_wave(race.bumps.mode[s], g.x, g.z, race.bumps.freq[s]);
        if (race.bumps.scaled[s]) b = b * w.speed_ramp;
        w.bump = b * amp;
    }
    c.x535 = u8(c.x535 & 0xEF);
    c.road_seg = c.g[0].seg;
    for (const ex::Ground& g : c.g)
        if (!g.miss && (g.flags & 1)) c.x535 = u8(c.x535 | 0x10);
}

// Phase 12 in the engine's order, the ground contact Gran Turismo 4's road.
void Session::gt3_chassis(size_t i) {
    ex::Car& c = cars_[i];
    const ex::RaceInputs& race = gt3_->race;
    ex::hub_offsets_xy(c);
    ex::speed_ramp(c);
    gt3_ground_contact(i);
    ex::terrain_factor(c);
    ex::suspension(c, nullptr);
    ex::attitude(c, hold_heading_[i] ? *hold_heading_[i] : c.heading);
    ex::bump_nudge(c);
    ex::pad_rumble(c);
    ex::steer_force(c, race.feel);
    ex::tyre_effects(c, race.effects, race.aids.course_category);
    ex::phase12_stub(c);
    ex::engine_sound(c, race.sound_scales);
    ex::effects_reset(c, 0, 0);
    ex::view_follow(c);
    ex::hub_offsets(c);
    ex::body_axes(c);
    ex::ground_frame(c);
    ex::speed_bookkeeping(c, race.prep.condition);
    ex::wheel_spin(c);
}

void Session::gt3_step_once(std::span<const race::CarInput> inputs, const Decider& decide, const std::function<void()>& near_pass) {
    Gt3Step& k = *gt3_;
    const u8 course_kind = k.race.aids.course_category == 0xFF ? 0 : k.race.aids.course_category;
    const bool countdown = holding_ || countdown_ > 0;
    k.race.prep.start_count = countdown ? 1 : 0;
    emits_.clear();
    std::vector<race::CarInput> car_inputs(cars_.size());
    // Phases 1 and 2 over every car before any driver decides.
    for (size_t i = 0; i < cars_.size(); ++i) {
        if (posed(i)) continue;
        ex::Car& c = cars_[i];
        if (i < inputs.size()) car_inputs[i] = inputs[i];
        ex::save_previous(c);
        const u16 hold = c.hold; // (a pit stop's counter, when the caller keeps it: set_pit_hold)
        if (i < pit_by_caller_.size() && pit_by_caller_[i]) c.hold = 0;
        ex::prep(c, k.race.prep);
        c.hold = hold;
    }
    // Phase 3: the driver's input. A computer driver's outputs come in as an analog pad's (its throttle and brake) and its own
    // steering command; the engine's pad path reads them for every car (its AI path is the engine's own drivers', which need
    // Gran Turismo 3's course lines).
    for (size_t i = 0; i < cars_.size(); ++i) {
        if (posed(i)) {
            race::CarInput none;
            if (decide) decide(i, none);
            continue;
        }
        ex::Car& c = cars_[i];
        Extra& x = extra_[i];
        race::CarInput& in = car_inputs[i];
        if (decide) decide(i, in);
        ex::PadFrame e;
        if (in.pad && !in.computer) {
            const rules::PadFrame f = rules::PadFrame::from_bytes(in.pad->bytes.data());
            e.flags = f.flags, e.kind = f.kind == 6 ? 4 : f.kind, e.shift = f.shift, e.steer = f.steer, e.throttle = f.throttle;
            e.brake = f.brake, e.back = f.back, e.third = f.third, e.clutch = f.clutch;
        } else {
            e.flags = 1 | 2 | 4, e.kind = 3;
            e.steer = gt3r::s16(std::lround(std::clamp(-in.steer, -1.0f, 1.0f) * 4096.0f));
            const u16 throttle = u16(std::lround(std::clamp(in.throttle, 0.0f, 1.0f) * 4096.0f));
            if (in.reverse) e.flags |= 8, e.back = throttle;
            else e.throttle = throttle;
            e.brake = u16(std::lround(std::clamp(in.brake, 0.0f, 1.0f) * 4096.0f));
            e.third = in.handbrake ? 1 : 0;
            const u8 buttons = u8((in.shift_up ? 1 : 0) | (in.shift_down ? 2 : 0));
            const u8 pressed = u8(buttons & ~x.prev_buttons);
            x.prev_buttons = buttons;
            e.shift = gt3r::s8(pressed & 1 ? 1 : pressed & 2 ? -1 : 0);
        }
        const gt3r::s8 control = in.computer ? gt3r::s8(in.control) : 0;
        const u8 driver_kind = c.driver_kind;
        c.control = 0, c.driver_kind = 0;
        ex::driver_input_pad(c, k.race.pad, e, course_kind);
        c.control = control, c.driver_kind = driver_kind;
        if (!std::isnan(in.steer_angle)) {
            const F lock = c.p.max_lock;
            c.steer_cmd = F(std::clamp(in.steer_angle, -lock.host(), lock.host()));
        }
        // (the collision step's steering input, as Gran Turismo 4's input phase leaves it in F +0x45C)
        gx_[i].input.steer_view = rules::steer_unit(c.steer_cmd) * F::raw(0x3F2AACD9);
    }
    // Phases 4 .. 9.
    for (size_t i = 0; i < cars_.size(); ++i) {
        if (posed(i)) continue;
        ex::Car& c = cars_[i];
        ex::wheel_steer(c);
        ex::slip_ratios(c, k.race.statics);
        ex::aids(c, k.race.aids);
        ex::dynamics(c, k.race.statics, k.race.gears, k.race.class_grip);
        ex::brake_heat(c, k.race.brake_heat);
        ex::clear_feedback(c);
    }
    for (size_t i = 0; i < posed_.size(); ++i)
        if (posed(i)) take_pose(i);
    // Gran Turismo 4's collision step (its walls and bodies), then the engine's proximity (the slipstream its dynamics reads).
    collide();
    if (near_pass) near_pass();
    ex::proximity(cars_, k.near);
    for (size_t i = 0; i < cars_.size(); ++i) {
        ex::Car& c = cars_[i];
        if (posed(i)) {
            publish(i);
            continue;
        }
        gt3_chassis(i);
        ex::tire_wear(c, k.race.prep.wear);
        ex::wear_flags(c, k.race.prep.wear, {});
        ex::flaps(c, rng_);
        publish(i);
    }
    if (countdown_ > 0) --countdown_;
    if (!countdown) ++steps_;
    ++run_steps_;
}

} // namespace gt4r::sim
