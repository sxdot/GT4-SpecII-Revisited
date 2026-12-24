// The public lobby list as the game keeps it (net/relay_directory.h): dropped when the directory stops answering, and without a
// lobby whose relay did not have it. A directory of the test's own answers on this machine; the time is the test's.

#include "test_framework.h"

#include "gt4r/net/relay_directory.h"
#include "net/rendezvous.h"
#include "net/socket.h"

#include <cstdlib>
#include <string>
#include <vector>

using namespace gt4r;

namespace {

double g_now = 0;
double test_clock() { return g_now; }

struct FakeDirectory {
    gt3r::net::UdpSocket socket;
    std::vector<std::string> codes{"ABCD2345", "EFGH2345"};
    bool answering = true;

    FakeDirectory() {
        g_now = 1000;
        gt3r::net::set_clock(test_clock);
        socket.open_local(0);
        const std::string at = "127.0.0.1:" + std::to_string(socket.local_port());
#if defined(_WIN32)
        _putenv_s("GT4R_DIRECTORY_HOST", at.c_str());
#else
        setenv("GT4R_DIRECTORY_HOST", at.c_str(), 1);
#endif
    }
    ~FakeDirectory() {
        gt3r::net::set_clock(nullptr);
#if defined(_WIN32)
        _putenv_s("GT4R_DIRECTORY_HOST", "");
#else
        unsetenv("GT4R_DIRECTORY_HOST");
#endif
    }
    // Answers what has come (3: BROWSE) with a LISTINGS (5).
    void serve() {
        u8 b[1400];
        gt3r::net::Address from;
        while (socket.wait_readable(5)) {
            const size_t n = socket.recv_from(from, b, sizeof b);
            if (n < 14 || b[5] != 3 || !answering) continue;
            gt3r::net::Writer w;
            for (char c : {'G', 'T', '4', 'D'}) w.u8_(u8(c));
            w.u8_(1), w.u8_(5), gt3r::net::put_u64(w, 0);
            w.u16_(u16(codes.size())), w.u16_(0), w.u8_(u8(codes.size()));
            for (const std::string& code : codes) {
                for (const std::string& s : {std::string("relay.test"), code, "Lobby " + code, std::string("tsukuba"), std::string("Tsukuba")}) w.str(s);
                w.u8_(1), w.u8_(6), w.u8_(0);
            }
            socket.send_to(from, w.data);
        }
    }
    // The game's frames and the directory's answers over `ms`.
    void run(net::RelayDirectory& d, double ms) {
        for (const double end = g_now + ms; g_now < end;) {
            g_now += 1000;
            d.poll();
            serve();
            d.poll();
        }
    }
};

} // namespace

TEST(relay_directory_list_goes_when_the_directory_is_silent) {
    FakeDirectory server;
    net::RelayDirectory d;
    d.browse("relay.test", "disc");
    server.run(d, 1000);
    CHECK(d.found().size() == 2);
    CHECK(d.error().empty());
    server.run(d, 60000); // (answered all along: kept)
    CHECK(d.found().size() == 2);

    server.answering = false;
    server.run(d, 8000);
    CHECK(d.found().size() == 2); // (a lost answer or two changes nothing)
    server.run(d, net::RelayDirectory::kStaleMs + 4000);
    CHECK(d.found().empty());
    CHECK(d.total() == 0);
    CHECK(!d.error().empty());

    server.answering = true;
    server.run(d, 12000);
    CHECK(d.found().size() == 2);
    CHECK(d.error().empty());
}

TEST(relay_directory_list_leaves_out_a_forgotten_lobby) {
    FakeDirectory server;
    net::RelayDirectory d;
    d.browse("relay.test", "disc");
    server.run(d, 1000);
    CHECK(d.found().size() == 2);
    d.forget("Relay.Test:47631", "abcd-2345"); // (however it is written)
    CHECK(d.found().size() == 1);
    CHECK(d.total() == 1);
    d.browse("relay.test", "disc"); // (the directory still lists it)
    server.run(d, 1000);
    CHECK(d.found().size() == 1);
    CHECK(!d.found().empty() && d.found()[0].code == "EFGH2345");
    server.run(d, net::RelayDirectory::kForgetMs + 11000); // (and open after all: listed again)
    CHECK(d.found().size() == 2);
}
