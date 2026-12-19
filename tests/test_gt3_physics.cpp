// Ours: Gran Turismo 3's vehicle step on Gran Turismo 4's cars (Session::Options::physics Gt3, src/gt4r/sim/session_gt3.cpp).
// Which drivelines it takes, and on the user's own disc: a car driven round Tsukuba under it (no NaN, it moves, it stays on the
// road, it changes gears), a copy of the session steps as the session does, and a Gran Turismo 4 session is as it was.

#include "gt4r/disc/disc.h"
#include "gt4r/formats/course/course_file.h"
#include "gt4r/formats/course/runway_gtrw.h"
#include "gt4r/sim/line_driver.h"
#include "gt4r/sim/program.h"
#include "gt4r/sim/rules_drive.h"
#include "gt4r/sim/session.h"
#include "sim/exact/tick.h"
#include "test_framework.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>

using namespace gt4r;
namespace rules = gt4r::sim::rules;
namespace ex = gt3r::sim::exact;

namespace {

Disc* full_disc() {
    for (Disc* d : test::reference_discs())
        if (d->info().game == Game::GT4 && sim::Program::load(*d).known()) return d;
    return nullptr;
}

db::SpecDb disc_db(Disc& disc) {
    gt3r::Volume* vol = &disc.volume();
    return db::SpecDb(
        [vol](const std::string& path) -> std::optional<Bytes> {
            const gt3r::Volume::Entry* e = vol->find(path);
            return e ? std::optional<Bytes>(vol->read(*e)) : std::nullopt;
        },
        [vol](const std::string& dir) { return vol->list_dir(dir); }, "american");
}

std::shared_ptr<const course::Runway> disc_road(Disc& disc, const std::string& course) {
    gt3r::Volume* vol = &disc.volume();
    const gt3r::Volume::Entry* f = vol->find("crs/" + course);
    if (!f) return nullptr;
    const Bytes data = vol->read(*f);
    std::optional<course::Runway> road = course::course_road(course::CourseFile::parse(data), data);
    return road ? std::make_shared<const course::Runway>(std::move(*road)) : nullptr;
}

std::unique_ptr<sim::Session> gt3_session(Disc& disc, db::SpecDb& db, const std::string& car, const std::string& course, sim::Session::Physics physics) {
    const sim::Program program = sim::Program::load(disc);
    std::shared_ptr<const course::Runway> road = disc_road(disc, course);
    std::vector<sim::Entry> e(1);
    if (!road || !sim::stock_car(db, program, car, e[0].equipment)) return nullptr;
    sim::Session::Options o;
    o.physics = physics;
    return std::make_unique<sim::Session>(db, program, road, e, sim::course_row(db, course), &o);
}

bool finite(const ex::Car& c) {
    return std::isfinite(c.pos.x.host()) && std::isfinite(c.pos.y.host()) && std::isfinite(c.pos.z.host()) && std::isfinite(c.speed.host()) &&
           std::isfinite(c.heading.host());
}

} // namespace

TEST(gt3_physics_drivelines_it_takes) {
    rules::DrivelineBlock d;
    d.gears = 6;
    CHECK(sim::Session::gt3_can_race(d));
    for (u8 kind : {u8(1), u8(2), u8(3), u8(4)}) {
        rules::DrivelineBlock k = d;
        k.kind = kind; // (the stepless boxes, a hybrid's one-speed box, the kind 4 box)
        CHECK(!sim::Session::gt3_can_race(k));
    }
    rules::DrivelineBlock motors = d;
    motors.layout = 7; // (the Acura DN-X's motors)
    CHECK(!sim::Session::gt3_can_race(motors));
}

TEST(gt3_physics_drives_a_lap_of_tsukuba) {
    Disc* disc = full_disc();
    if (!disc) {
        std::printf("  (skipped: no Gran Turismo 4 disc)\n");
        return;
    }
    db::SpecDb db = disc_db(*disc);
    for (const char* car : {"impreza_wrx_sti_c_04", "nsx_r_02", "rx7_spiritr_a_02"}) {
        std::unique_ptr<sim::Session> s = gt3_session(*disc, db, car, "tsukuba", sim::Session::Physics::Gt3);
        if (!s) {
            std::printf("  (no car %s)\n", car);
            continue;
        }
        CHECK(s->physics() == sim::Session::Physics::Gt3);
        sim::LineDriver driver(*s, 0);
        float top = 0, along = 0;
        int top_gear = 0, off = 0;
        bool ok = true;
        for (int i = 0; i < 60 * 70 && ok; ++i) {
            race::CarInput in = driver.drive(1.0f, true);
            s->step_once(std::span<const race::CarInput>(&in, 1));
            const ex::Car& c = s->record(0);
            ok = finite(c);
            const race::CarState& st = s->cars()[0];
            top = std::max(top, st.speed * 3.6f), top_gear = std::max(top_gear, st.gear);
            along = std::max(along, st.course_v + float(st.lap) * s->ground().road().length);
            int air = 0;
            for (const race::WheelState& w : st.wheels) air += w.on_ground ? 0 : 1;
            if (air == 4) ++off;
        }
        std::printf("  %s: top %.0f km/h, gear %d, %.0f m along, %d steps airborne\n", car, double(top), top_gear, double(along), off);
        CHECK(ok);
        CHECK(top > 100);
        CHECK(top_gear >= 3);
        CHECK(along > 1500);
        CHECK(off < 60);
    }
}

TEST(gt3_physics_copy_steps_as_the_session) {
    Disc* disc = full_disc();
    if (!disc) {
        std::printf("  (skipped: no Gran Turismo 4 disc)\n");
        return;
    }
    db::SpecDb db = disc_db(*disc);
    std::unique_ptr<sim::Session> s = gt3_session(*disc, db, "nsx_r_02", "tsukuba", sim::Session::Physics::Gt3);
    CHECK(s != nullptr);
    if (!s) return;
    race::CarInput gas;
    gas.throttle = 1;
    for (int i = 0; i < 120; ++i) s->step_once(std::span<const race::CarInput>(&gas, 1));
    sim::Session copy(*s);
    CHECK(copy.physics() == sim::Session::Physics::Gt3);
    for (int i = 0; i < 240; ++i) {
        s->step_once(std::span<const race::CarInput>(&gas, 1));
        copy.step_once(std::span<const race::CarInput>(&gas, 1));
    }
    CHECK(s->record(0).pos.x.bits == copy.record(0).pos.x.bits && s->record(0).pos.y.bits == copy.record(0).pos.y.bits &&
          s->record(0).speed.bits == copy.record(0).speed.bits);
}

TEST(gt3_physics_leaves_gt4_sessions_alone) {
    Disc* disc = full_disc();
    if (!disc) {
        std::printf("  (skipped: no Gran Turismo 4 disc)\n");
        return;
    }
    db::SpecDb db = disc_db(*disc);
    std::unique_ptr<sim::Session> a = gt3_session(*disc, db, "nsx_r_02", "tsukuba", sim::Session::Physics::Gt4);
    std::unique_ptr<sim::Session> b = gt3_session(*disc, db, "nsx_r_02", "tsukuba", sim::Session::Physics::Gt3);
    CHECK(a && b);
    if (!a || !b) return;
    CHECK(a->physics() == sim::Session::Physics::Gt4);
    // (the two steps' cars differ: Gran Turismo 3's converter makes its own parameter block)
    race::CarInput gas;
    gas.throttle = 1;
    for (int i = 0; i < 300; ++i) {
        a->step_once(std::span<const race::CarInput>(&gas, 1));
        b->step_once(std::span<const race::CarInput>(&gas, 1));
    }
    std::printf("  after 5 s at full throttle: GT4 %.1f km/h, GT3 %.1f km/h\n", double(a->cars()[0].speed * 3.6f), double(b->cars()[0].speed * 3.6f));
    CHECK(a->cars()[0].speed > 10 && b->cars()[0].speed > 10);
}
