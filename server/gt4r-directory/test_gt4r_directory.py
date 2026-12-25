"""The directory's best laps: the cookie, the website's answers passed on, and the limits."""

import http.server
import json
import struct
import threading
import unittest

import gt4r_directory as d

ADDR = ("192.0.2.1", 5000)


class Sock:
    def __init__(self):
        self.sent = []

    def sendto(self, data, addr):
        self.sent.append(data)


class Website(http.server.BaseHTTPRequestHandler):
    answer, got = (200, {"saved": True, "rank": 3}), []

    def do_POST(self):
        Website.got.append((self.headers["X-SpecII-Key"], json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
        body = json.dumps(Website.answer[1]).encode()
        self.send_response(Website.answer[0])
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def lap(ms=61234):
    text = d._string
    return (text("ab" * 16) + text("Racer") + text("gt4:1") + text("tsukuba") + text("car") + struct.pack("<I", ms) + text("0.9.9") +
            text("1.2.3") + bytes((2,)) + struct.pack("<II", ms + 900, ms) + text("cd" * 32) + bytes((3,)))


class BestLaps(unittest.TestCase):
    def setUp(self):
        self.web = http.server.HTTPServer(("127.0.0.1", 0), Website)
        threading.Thread(target=self.web.serve_forever, daemon=True).start()
        d.SCORES_URL, d.SCORES_KEY = f"http://127.0.0.1:{self.web.server_port}/", "k"
        Website.answer, Website.got = (200, {"saved": True, "rank": 3}), []
        self.directory, self.sock = d.Directory(), Sock()

    def tearDown(self):
        self.web.shutdown()
        self.web.server_close()

    def ask(self, body, cookie=None):
        if cookie is None:
            cookie = self.directory._cookie(ADDR, int(d.time.time() // 30))
        self.directory.rate.clear()
        self.directory.handle(self.sock, d.Directory._packet(d.SUBMIT_TIME, cookie, body).ljust(1200, b"\0"), ADDR)
        return self.sock.sent[-1]

    def result(self, packet):
        self.assertEqual(packet[5], d.TIME_RESULT)
        status, rank = struct.unpack("<BH", packet[14:17])
        return status, rank, packet[18:].decode()

    def test_needs_the_cookie(self):
        self.assertEqual(self.ask(lap(), cookie=1)[5], d.CHALLENGE)
        self.assertEqual(Website.got, [])

    def test_passes_the_answers_on(self):
        self.assertEqual(self.result(self.ask(lap())), (d.TIME_SAVED, 3, ""))
        key, entry = Website.got[0]
        self.assertEqual((key, entry["course"], entry["time_ms"], entry["name"]), ("k", "tsukuba", 61234, "Racer"))
        self.assertEqual((entry["ticket"], entry["laps"], entry["signature"], entry["tune"]), ("1.2.3", [62134, 61234], "cd" * 32, 3))
        Website.answer = (200, {"saved": False, "held": True, "rank": 0})
        self.assertEqual(self.result(self.ask(lap())), (d.TIME_HELD, 0, ""))
        Website.answer = (200, {"saved": False, "rank": 2})
        self.assertEqual(self.result(self.ask(lap())), (d.TIME_SLOWER, 2, ""))
        Website.answer = (422, {"error": "no such track"})
        self.assertEqual(self.result(self.ask(lap())), (d.TIME_REFUSED, 0, "no such track"))
        Website.answer = (500, {})
        self.assertEqual(self.result(self.ask(lap()))[0], d.TIME_UNAVAILABLE)

    def test_without_a_key_or_whole_packet(self):
        d.SCORES_KEY = ""
        self.assertEqual(self.result(self.ask(lap()))[0], d.TIME_UNAVAILABLE)
        self.directory.handle(self.sock, d.Directory._packet(d.SUBMIT_TIME, self.directory._cookie(ADDR, int(d.time.time() // 30)), b"\x20ab"), ADDR)
        self.assertEqual(self.sock.sent[-1][5], d.ERROR)
        self.assertEqual(Website.got, [])

    def test_limits_one_address(self):
        kinds = [self.result(self.ask(lap()))[0] for _ in range(d.TIMES_PER_MINUTE + 1)]
        self.assertEqual(kinds, [d.TIME_SAVED] * d.TIMES_PER_MINUTE + [d.TIME_UNAVAILABLE])

    def test_tickets(self):
        cookie = self.directory._cookie(ADDR, int(d.time.time() // 30))
        body = d._string("ab" * 16) + d._string("tsukuba") + d._string("car")
        self.directory.handle(self.sock, d.Directory._packet(d.TICKET_REQUEST, cookie, body).ljust(1200, b"\0"), ADDR)
        packet = self.sock.sent[-1]
        self.assertEqual((packet[5], packet[14]), (d.TICKET, d.TIME_SAVED))
        ms, nonce, mac = packet[16:16 + packet[15]].decode().split(".")
        message = "\n".join(("specii-ticket", ms, nonce, "ab" * 16, "tsukuba", "car")).encode()
        self.assertEqual(mac, d.hmac.new(b"k", message, d.hashlib.sha256).digest()[:16].hex())
        self.assertLess(abs(int(ms) / 1000 - d.time.time()), 5)
        self.assertNotEqual(d.make_ticket("a", "b", "c", 1).split(".")[1], d.make_ticket("a", "b", "c", 1).split(".")[1])
        d.SCORES_KEY = ""
        self.directory.handle(self.sock, d.Directory._packet(d.TICKET_REQUEST, cookie, body).ljust(1200, b"\0"), ADDR)
        self.assertEqual(self.sock.sent[-1][14], d.TIME_UNAVAILABLE)

    def test_board(self):
        cookie = self.directory._cookie(ADDR, int(d.time.time() // 30))
        asked = []
        rows = [{"course": "tsukuba", "course_name": "Tsukuba Circuit", "player": f"Racer{i}", "car_name": "Nissan CALSONIC SKYLINE (JGTC) '00",
                 "time_ms": 60000 + i, "tune": i % 2 * 5, "car": "skyline_jgtc_00", "class": 2, "drivetrain": 2, "rank": i + 1, "set_at": 1797842379}
                for i in range(30)]
        fetch, d.fetch_board = d.fetch_board, lambda *key: asked.append(key) or rows
        try:
            def ask(course, tune, offset):
                body = d._string(course) + bytes((tune,)) + d.struct.pack("<H", offset)
                self.directory.rate.clear()  # (more a second here than a game asks)
                self.directory.handle(self.sock, d.Directory._packet(d.BOARD_REQUEST, cookie, body), ADDR)
                packet = self.sock.sent[-1]
                self.assertEqual(packet[5], d.BOARD)
                self.assertLessEqual(len(packet), d.REPLY_LIMIT)
                status, total, at, count = d.struct.unpack("<BHHB", packet[14:20])
                r, out = d.Reader(packet[20:]), []
                for _ in range(count):
                    out.append((r.string(), r.string(), r.string(), r.string(), r.u32(), r.u8()))
                self.assertEqual(r.pos, len(r.body))
                return status, total, at, out
            status, total, at, first = ask("tsukuba", 2, 0)
            self.assertEqual((status, total, at), (d.TIME_SAVED, 30, 0))
            self.assertEqual(first[0], ("tsukuba", "Tsukuba Circuit", "Racer0", "Nissan CALSONIC SKYLINE (JGTC) '00", 60000, 0))
            self.assertLess(len(first), 30)  # (one reply does not hold them all: the game asks on)
            _, _, at, rest = ask("tsukuba", 2, len(first))
            self.assertEqual((at, rest[0][2]), (len(first), f"Racer{len(first)}"))
            self.assertEqual(asked, [("tsukuba", "tuned", "", "", "")])  # (the second answer came from the cache)
            self.assertEqual(rest[1 - len(first) % 2][5], 1)  # (tuned is 1 to a game that knows no more)

            # A game that reads the details: its filters asked of the website, and each row with the rest of its columns.
            body = d._string("tsukuba") + b"\x00\x00\x00" + bytes((1, 2, 5)) + d._string("skyline_jgtc_00")
            self.directory.handle(self.sock, d.Directory._packet(d.BOARD_REQUEST, cookie, body.ljust(1186, b"\0")), ADDR)
            packet = self.sock.sent[-1]
            self.assertEqual((packet[5], asked[-1]), (d.BOARD_DETAILS, ("tsukuba", "", "gt500", "4WD", "skyline_jgtc_00")))
            self.assertLessEqual(len(packet), d.REPLY_LIMIT)
            r = d.Reader(packet[20:])
            r.string(), r.string(), r.string(), r.string(), r.u32(), r.u8()
            self.assertEqual((r.string(), r.u8(), r.u8(), r.u16(), r.u32()), ("skyline_jgtc_00", 2, 2, 1, 1797842379))
            # An older game's request, zeros to its end.
            body = d._string("tsukuba") + b"\x00\x00\x00"
            self.directory.handle(self.sock, d.Directory._packet(d.BOARD_REQUEST, cookie, body.ljust(1186, b"\0")), ADDR)
            self.assertEqual(self.sock.sent[-1][5], d.BOARD)
            # A leaderboard's further parts are no more questions; a part of one not asked for before is.
            self.directory.boards_rate.clear()
            self.assertEqual({ask("tsukuba", 2, 1)[0] for _ in range(d.BOARDS_PER_MINUTE + 5)}, {d.TIME_SAVED})
            self.assertEqual([ask("tsukuba", 2, 0)[0] for _ in range(d.BOARDS_PER_MINUTE + 1)], [d.TIME_SAVED] * d.BOARDS_PER_MINUTE + [d.TIME_UNAVAILABLE])
            self.assertEqual(ask("autumn", 0, 1)[0], d.TIME_UNAVAILABLE)
            self.directory.boards_rate.clear()
            d.fetch_board = lambda *key: None
            self.assertEqual(ask("suzuka", 0, 0)[0], d.TIME_UNAVAILABLE)
        finally:
            d.fetch_board = fetch


class ClosedSessions(unittest.TestCase):
    """A lobby whose relay session closed is hidden: its host's game could go on listing it, a lobby nobody can join."""

    def test_hidden_while_its_relay_says_closed(self):
        import socket, time
        relay_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        relay_sock.bind(("127.0.0.1", 0))
        self.addCleanup(relay_sock.close)
        open_codes = {"OPENCODE"}

        def fake_relay():
            while True:
                try:
                    data, addr = relay_sock.recvfrom(512)
                except OSError:
                    return
                if len(data) < d.RV_MIN_REQUEST or data[:4] != d.RV_MAGIC or data[6] != d.RV_SESSION_QUERY:
                    continue
                code = d.Reader(data[7 + 8 + 6:]).string()
                relay_sock.sendto(d.RV_MAGIC + struct.pack("<HB", 3, d.RV_SESSION_INFO) + d._string(code) +
                                  bytes((code in open_codes,)), addr)

        threading.Thread(target=fake_relay, daemon=True).start()
        directory = d.Directory()
        relay = "127.0.0.1:%d" % relay_sock.getsockname()[1]
        row = {"disc": "gt4-specii", "track": "t", "track_name": "T", "players": [{"name": "p", "position": 0, "lap": 0}],
               "player_limit": 8, "racing": False, "game": "gt4r-specii", "owner": "x", "updated": time.time()}
        for r, code in ((relay, "OPENCODE"), (relay, "DEADCODE"), ("relay.example.invalid", "NOANSWER")):
            directory.rows[(r, code)] = dict(row, relay=r, code=code, name=code)
        listed = lambda: sorted(l["code"] for l in directory.snapshot({"game": ["gt4r-specii"]})["lobbies"])
        directory.check_sessions()
        self.assertEqual(listed(), ["NOANSWER", "OPENCODE"])  # (a relay that does not answer hides nothing)
        open_codes.add("DEADCODE")  # (its host came back: the relay restored it)
        directory.check_sessions()
        self.assertEqual(listed(), ["DEADCODE", "NOANSWER", "OPENCODE"])

    def test_spectating(self):
        import time
        directory = d.Directory()
        row = {"relay": "relay.test", "code": "ABCD2345", "name": "n", "disc": "gt4-specii", "track": "t", "track_name": "T",
               "players": [{"name": "p", "position": 1, "lap": 2}], "player_limit": 8, "racing": True, "game": "gt4r-specii",
               "owner": "x", "updated": time.time()}
        key = ("relay.test", "ABCD2345")
        directory.rows[key] = row
        check = d.check_sessions
        self.addCleanup(setattr, d, "check_sessions", check)

        def after(flags, spectators, racing=True):
            row["racing"] = racing
            d.check_sessions = lambda rows: {key: (True, flags, spectators)}
            directory.check_sessions()
            return directory.snapshot({})["lobbies"][0], d.racing_byte(row)

        lobby = directory.snapshot({})["lobbies"][0]  # (not asked yet)
        self.assertEqual((lobby["spectating_allowed"], lobby["watchable"], lobby["watch_link"], lobby["spectators"]), (None, False, None, 0))
        lobby, byte = after(None, 0)  # an older relay
        self.assertEqual((lobby["spectating_allowed"], lobby["watchable"], byte), (None, False, 1))
        lobby, byte = after(0, 0)  # an older host, or one that forbids it
        self.assertEqual((lobby["spectating_allowed"], lobby["watchable"], byte), (False, False, 1))
        lobby, byte = after(1, 1, racing=False)
        self.assertEqual((lobby["spectating_allowed"], lobby["watchable"], byte), (True, False, 0))
        lobby, byte = after(3, 4)
        self.assertEqual((lobby["watchable"], lobby["spectators"], byte), (True, 4, 3))
        self.assertEqual(lobby["watch_link"], "gt4specii://join/ABCD2345?server=relay.test&watch=1")
        self.assertNotIn("flags", lobby)
        whole = directory.snapshot({})
        self.assertEqual((whole["watchable_count"], whole["spectator_count"]), (1, 4))

    def test_relay_address(self):
        self.assertEqual(d.relay_address("relay.gtmods.site"), ("relay.gtmods.site", 47631))
        self.assertEqual(d.relay_address("1.2.3.4:9"), ("1.2.3.4", 9))
        self.assertEqual(d.relay_address("[::1]:5"), ("::1", 5))


if __name__ == "__main__":
    unittest.main()
