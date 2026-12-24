// The online scoreboard's upload (net/time_upload.h) against a directory on the loopback, and which runs may go on the board.

#include "gt4r/menu/scoreboard_run.h"
#include "gt4r/net/time_upload.h"
#include "net/protocol.h"
#include "net/rendezvous.h"
#include "net_ports.h"
#include "test_framework.h"

#include <functional>

using namespace gt4r;
using gt4r::menu::scoreboard_run;
namespace rv = gt3r::net;

namespace {

double g_now = 1000;
struct Clock {
    Clock() { rv::set_clock([] { return g_now; }); }
    ~Clock() { rv::set_clock(nullptr); }
};

Bytes answer(u8 type, u64 cookie, const std::function<void(rv::Writer&)>& body) {
    rv::Writer w;
    for (char c : {'G', 'T', '4', 'D'}) w.u8_(u8(c));
    w.u8_(1), w.u8_(type), rv::put_u64(w, cookie);
    body(w);
    return w.data;
}

struct Server {
    rv::UdpSocket socket;
    rv::Address from;
    u8 packet[1400];
    bool receive() { return socket.wait_readable(2000) && socket.recv_from(from, packet, sizeof packet) == 1200; }
};

net::BestLap lap() { return {std::string(32, 'a'), "Racer", "gt4:1", "tsukuba", "some_car_00", 61234, "0.9.9", {62000, 61234}, "1.2.3"}; }

} // namespace

TEST(time_upload_answers_the_cookie_and_reads_the_result) {
    Clock clock;
    Server server;
    CHECK(server.socket.open_local(0));
    net::TimeUpload up;
    up.set_server("127.0.0.1:" + std::to_string(server.socket.local_port()));
    up.start(lap());
    CHECK(server.receive());
    CHECK(server.packet[5] == 8);
    server.socket.send_to(server.from, answer(6, 0x1122334455667788ull, [](rv::Writer& w) { w.u8_(8); }));
    for (int i = 0; i < 200 && !server.socket.wait_readable(10); ++i) up.poll();
    CHECK(server.receive());
    rv::Reader r(ByteSpan(server.packet + 6, 1194));
    CHECK(rv::get_u64(r) == 0x1122334455667788ull);
    CHECK(r.str() == std::string(32, 'a') && r.str() == "Racer" && r.str() == "gt4:1" && r.str() == "tsukuba" && r.str() == "some_car_00");
    CHECK(r.u32_() == 61234u && r.str() == "0.9.9" && r.str() == "1.2.3");
    CHECK(r.u8_() == 2 && r.u32_() == 62000u && r.u32_() == 61234u);
    CHECK(r.str() == net::lap_signature(lap()) && r.u8_() == 0 && r.ok()); // ("" in a build without the key)
    server.socket.send_to(server.from, answer(9, 0x1122334455667788ull, [](rv::Writer& w) { w.u8_(1), w.u16_(4), w.str(""); }));
    for (int i = 0; i < 2000000 && up.state() == net::TimeUpload::State::Sending; ++i) up.poll();
    CHECK(up.state() == net::TimeUpload::State::Saved);
    CHECK(up.rank() == 4);
    CHECK(up.take_answer() && !up.take_answer());
}

TEST(time_upload_sends_again_then_gives_up) {
    Clock clock;
    Server server;
    CHECK(server.socket.open_local(0));
    net::TimeUpload up;
    up.set_server("127.0.0.1:" + std::to_string(server.socket.local_port()));
    up.start(lap());
    CHECK(server.receive());
    g_now += net::TimeUpload::kRetryMs + 1;
    up.poll();
    CHECK(server.receive());
    g_now += net::TimeUpload::kGiveUpMs;
    up.poll();
    CHECK(up.state() == net::TimeUpload::State::Failed);
}

TEST(scoreboard_takes_whole_laps_the_player_drove) {
    menu::RaceResult r;
    r.best_lap_ms = 61234;
    CHECK(scoreboard_run("single_race", r) && scoreboard_run("solo_event", r) && scoreboard_run("championship", r) && scoreboard_run("time_trial", r));
    CHECK(!scoreboard_run("license", r) && !scoreboard_run("mission", r) && !scoreboard_run("machinetest", r) && !scoreboard_run("", r));
    r.finished = false;
    CHECK(!scoreboard_run("single_race", r) && scoreboard_run("freerun", r));
    r.finished = true, r.bspec_distance_m = 10;
    CHECK(!scoreboard_run("single_race", r));
    r.bspec_distance_m = 0, r.watched = true;
    CHECK(!scoreboard_run("single_race", r));
    r.watched = false, r.best_lap_ms = 0;
    CHECK(!scoreboard_run("single_race", r));
}

TEST(time_upload_signs_as_the_website_checks) {
    // (server: SpecIILapSignature, the same message and HMAC-SHA256)
    const std::string key = "test-key";
    CHECK(net::lap_signature(ByteSpan(reinterpret_cast<const u8*>(key.data()), key.size()), lap()) ==
          "f998dd452512e621bc78712ff7ea26b8bb2fe9e6cb0c0a3354bc3ff547996d86");
}

TEST(race_ticket_answers_the_cookie_and_reads_the_ticket) {
    Clock clock;
    Server server;
    CHECK(server.socket.open_local(0));
    net::RaceTicket ticket;
    ticket.set_server("127.0.0.1:" + std::to_string(server.socket.local_port()));
    ticket.start(std::string(32, 'a'), "tsukuba", "some_car_00");
    CHECK(server.receive());
    CHECK(server.packet[5] == 10);
    server.socket.send_to(server.from, answer(6, 7, [](rv::Writer& w) { w.u8_(10); }));
    for (int i = 0; i < 200 && !server.socket.wait_readable(10); ++i) ticket.poll();
    CHECK(server.receive());
    rv::Reader r(ByteSpan(server.packet + 6, 1194));
    CHECK(rv::get_u64(r) == 7 && r.str() == std::string(32, 'a') && r.str() == "tsukuba" && r.str() == "some_car_00");
    server.socket.send_to(server.from, answer(11, 7, [](rv::Writer& w) { w.u8_(1), w.str("123.abc.def"); }));
    for (int i = 0; i < 2000000 && ticket.state() == net::RaceTicket::State::Asking; ++i) ticket.poll();
    CHECK(ticket.state() == net::RaceTicket::State::Ready && ticket.ticket() == "123.abc.def");
    CHECK(ticket.is_for("tsukuba", "some_car_00") && !ticket.is_for("suzuka", "some_car_00"));
}

TEST(time_upload_reads_a_held_time) {
    Clock clock;
    Server server;
    CHECK(server.socket.open_local(0));
    net::TimeUpload up;
    up.set_server("127.0.0.1:" + std::to_string(server.socket.local_port()));
    up.start(lap());
    CHECK(server.receive());
    server.socket.send_to(server.from, answer(9, 0, [](rv::Writer& w) { w.u8_(5), w.u16_(0), w.str(""); }));
    for (int i = 0; i < 2000000 && up.state() == net::TimeUpload::State::Sending; ++i) up.poll();
    CHECK(up.state() == net::TimeUpload::State::Held);
}

TEST(board_query_reads_its_rows_in_parts) {
    Clock clock;
    Server server;
    CHECK(server.socket.open_local(0));
    net::BoardQuery board;
    board.set_server("127.0.0.1:" + std::to_string(server.socket.local_port()));
    board.start("tsukuba", net::BoardQuery::Tune::Tuned);
    auto row = [](rv::Writer& w, const char* player, u32 ms, u8 tuned) {
        w.str("tsukuba"), w.str("Tsukuba Circuit"), w.str(player), w.str("Nissan CALSONIC SKYLINE (JGTC) '00"), w.u32_(ms), w.u8_(tuned);
    };
    auto asked = [&](u16 offset) {
        rv::Reader r(ByteSpan(server.packet + 6, 1194));
        rv::get_u64(r);
        const std::string course = r.str();
        const u8 tune = r.u8_();
        return course == "tsukuba" && tune == 2 && r.u16_() == offset && r.ok();
    };
    CHECK(server.receive() && server.packet[5] == 12 && asked(0));
    // Three rows in two answers: the second asked from the first's end.
    server.socket.send_to(server.from, answer(13, 0, [&](rv::Writer& w) { w.u8_(1), w.u16_(3), w.u16_(0), w.u8_(2), row(w, "A", 60000, 1), row(w, "B", 60500, 0); }));
    for (int i = 0; i < 200 && !server.socket.wait_readable(10); ++i) board.poll();
    CHECK(server.receive() && asked(2));
    server.socket.send_to(server.from, answer(13, 0, [&](rv::Writer& w) { w.u8_(1), w.u16_(3), w.u16_(2), w.u8_(1), row(w, "C", 61000, 1); }));
    for (int i = 0; i < 2000000 && board.state() == net::BoardQuery::State::Asking; ++i) board.poll();
    CHECK(board.state() == net::BoardQuery::State::Ready && board.rows().size() == 3);
    CHECK(board.rows()[0].player == "A" && board.rows()[0].tuned && board.rows()[0].time_ms == 60000);
    CHECK(board.rows()[2].player == "C" && board.rows()[2].course_name == "Tsukuba Circuit");
    // Not available: failed.
    board.start("", net::BoardQuery::Tune::Both);
    CHECK(server.receive() && server.packet[5] == 12);
    server.socket.send_to(server.from, answer(13, 0, [](rv::Writer& w) { w.u8_(4), w.u16_(0), w.u16_(0), w.u8_(0); }));
    for (int i = 0; i < 2000000 && board.state() == net::BoardQuery::State::Asking; ++i) board.poll();
    CHECK(board.state() == net::BoardQuery::State::Failed);
}

// The website's filters go with the request, and a directory that knows them answers with every column.
TEST(board_query_asks_with_filters_and_reads_details) {
    Clock clock;
    Server server;
    CHECK(server.socket.open_local(0));
    net::BoardQuery board;
    board.set_server("127.0.0.1:" + std::to_string(server.socket.local_port()));
    board.start("", net::BoardQuery::Filter{net::BoardQuery::Tune::Stock, 2, 5, "skyline_jgtc_00"});
    CHECK(server.receive() && server.packet[5] == 12);
    rv::Reader r(ByteSpan(server.packet + 6, 1194));
    rv::get_u64(r);
    CHECK(r.str().empty() && r.u8_() == 1 && r.u16_() == 0);
    CHECK(r.u8_() == 1 && r.u8_() == 2 && r.u8_() == 5 && r.str() == "skyline_jgtc_00" && r.ok());
    server.socket.send_to(server.from, answer(14, 0, [&](rv::Writer& w) {
        w.u8_(1), w.u16_(1), w.u16_(0), w.u8_(1);
        w.str("tsukuba"), w.str("Tsukuba Circuit"), w.str("A"), w.str("Skyline"), w.u32_(60000), w.u8_(6);
        w.str("skyline_jgtc_00"), w.u8_(2), w.u8_(99), w.u16_(7), w.u32_(1797842379);
    }));
    for (int i = 0; i < 2000000 && board.state() == net::BoardQuery::State::Asking; ++i) board.poll();
    CHECK(board.state() == net::BoardQuery::State::Ready && board.detailed() && board.rows().size() == 1);
    const net::BoardQuery::Row& row = board.rows()[0];
    CHECK(row.tuned && row.tune == 6 && row.car == "skyline_jgtc_00" && row.car_class == 2 && row.rank == 7 && row.set_at == 1797842379);
    CHECK(row.drivetrain == 0); // (one this game does not know)
}

// A server's name is looked up off the menus' thread: start() returns at once, and the answer is taken up by poll().
TEST(board_query_looks_a_name_up_without_waiting) {
    Clock clock;
    Server server;
    CHECK(server.socket.open_local(0));
    net::BoardQuery board;
    board.set_server("localhost:" + std::to_string(server.socket.local_port()));
    board.start("tsukuba", net::BoardQuery::Tune::Both);
    CHECK(board.state() == net::BoardQuery::State::Asking);
    for (int i = 0; i < 500 && !server.socket.wait_readable(10); ++i) board.poll();
    CHECK(server.receive() && server.packet[5] == 12);
}
