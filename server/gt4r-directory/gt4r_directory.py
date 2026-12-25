#!/usr/bin/env python3
"""Public lobby directory plus read-only HTTP JSON API for GT4 SpecII Revisited."""

from __future__ import annotations

import hashlib
import hmac
import http.server
import json
import os
import secrets
import socket
import socketserver
import struct
import threading
import time
import urllib.error
import urllib.request
from urllib.parse import parse_qs, quote, urlparse

MAGIC = b"GT4D"
VERSION = 1
PUBLISH, WITHDRAW, BROWSE, ACK, LISTINGS, CHALLENGE, ERROR, SUBMIT_TIME, TIME_RESULT, TICKET_REQUEST, TICKET, BOARD_REQUEST, BOARD, BOARD_DETAILS = range(1, 15)
# A best lap's answer: kept, not faster than the player's own, refused (the text says why), not taken now, or held for the
# website's administrators to look at.
TIME_SAVED, TIME_SLOWER, TIME_REFUSED, TIME_UNAVAILABLE, TIME_HELD = range(1, 6)
PORT = int(os.environ.get("GT4R_DIRECTORY_PORT", "47632"))
HTTP_HOST = os.environ.get("GT4R_API_HOST", "127.0.0.1")
HTTP_PORT = int(os.environ.get("GT4R_API_PORT", "8765"))
ALLOW_ORIGIN = os.environ.get("GT4R_API_ORIGIN", "https://gtmods.site")
TTL = 20.0
PAGE_SIZE = 8
MAX_LOBBIES = 2000
# The games whose lobbies are listed: the id a game sends (after a lobby's racing byte in PUBLISH, after the offset in BROWSE),
# its name on the website and its join links' scheme. GT4 SpecII Revisited's builds before 1.0.1 send none: theirs.
GAMES = {
    "gt3r": ("GT3-Revisited", "gt3r"),
    "gt4r": ("GT4-Revisited", "gt4r"),
    "gt4r-specii": ("GT4 SpecII Revisited", "gt4specii"),
}
DEFAULT_GAME = "gt4r-specii"


def optional_game(r: "Reader") -> str:
    """The game id at the end of a request ("" past its end or in its zero padding: SpecII); ValueError for one not listed."""
    game = r.string(24).strip().lower() if r.pos < len(r.body) else ""
    game = game or DEFAULT_GAME
    if game not in GAMES:
        raise ValueError("unknown game")
    return game
# The website's server on this machine, which keeps the best laps; without the key none are taken.
SCORES_URL = os.environ.get("GT4R_SCORES_URL", "http://127.0.0.1:8090/api/v1/specii/times")
SCORES_KEY = os.environ.get("GT4R_SCORES_KEY", "")
TIMES_PER_MINUTE = 20
TICKETS_PER_MINUTE = 20
BOARDS_PER_MINUTE = 60
BOARD_PARTS_PER_MINUTE = 1200  # the further parts of a leaderboard already here: a long one takes several
MAX_LAPS = 200
# The leaderboard as the game's Leaderboards page asks for it (BOARD_REQUEST): the website's times, kept a little while.
BOARD_URL = os.environ.get("GT4R_BOARD_URL", SCORES_URL)
BOARD_TTL = 30.0
BOARD_TUNES = ("", "stock", "tuned")
BOARD_CLASSES = ("", "gt300", "gt500", "rally")  # (as the website names them; the place is the number sent)
BOARD_DRIVETRAINS = ("", "FF", "FR", "MR", "RR", "4WD")
REPLY_LIMIT = 1200  # a datagram that every way to a player carries: a VPN's (1280 with its headers) drops a longer one whole


RELAY_PORT = 47631
# Lobbies whose relay session closed are hidden: a host's game could go on listing its lobby after its session ended,
# and players who picked it were told "no session with that code". Every CHECK_EVERY seconds the directory asks each
# listed lobby's relay (SessionQuery); a relay that does not answer (one without SessionQuery) hides nothing.
CHECK_EVERY = 10.0
CHECK_WAIT = 2.0
# What a relay that carries spectators adds to its answer (the game's docs/specs/spectate.md): the host lets its races be
# watched, a race is on that can be watched now, and how many watch it.
SPECTATING_ALLOWED, SPECTATING_NOW = 1, 2
RV_MAGIC, RV_VERSION, RV_SESSION_QUERY, RV_SESSION_INFO, RV_MIN_REQUEST = b"GT3S", 3, 17, 18, 64


def relay_address(relay: str) -> tuple[str, int] | None:
    """The host and port of a relay as relay_name writes it."""
    if relay.startswith("["):
        host, _, port = relay[1:].partition("]")
        port = port.lstrip(":")
    elif relay.count(":") == 1:
        host, _, port = relay.partition(":")
    else:
        host, port = relay, ""
    try:
        return host, int(port) if port else RELAY_PORT
    except ValueError:
        return None


def session_query(code: str) -> bytes:
    body = RV_MAGIC + struct.pack("<HB", RV_VERSION, RV_SESSION_QUERY) + struct.pack("<QHHH", 0, 0, 0, 0) + _string(code)
    return body + bytes(max(0, RV_MIN_REQUEST - len(body)))


def check_sessions(rows: list[tuple[str, str]], wait: float = CHECK_WAIT) -> dict[tuple[str, str], tuple[bool, int | None, int]]:
    """(relay, code) -> whether the relay says its session is open, its SPECTATING_ bits (None from a relay without
    spectators) and how many watch; lobbies whose relay did not answer are left out."""
    targets: dict[tuple, str] = {}
    for relay, code in rows:
        where = relay_address(relay)
        if not where:
            continue
        try:
            for info in socket.getaddrinfo(where[0], where[1], type=socket.SOCK_DGRAM):
                if info[0] == socket.AF_INET:  # (the relays answer on IPv4)
                    targets[info[4][:2]] = relay
                    break
        except OSError:
            continue
    answers: dict[tuple[str, str], tuple[bool, int | None, int]] = {}
    if not targets:
        return answers
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        by_relay = {relay: addr for addr, relay in targets.items()}
        asked = 0
        for relay, code in rows:
            if relay in by_relay:
                sock.sendto(session_query(code), by_relay[relay])
                asked += 1
                if asked % 5 == 0:
                    time.sleep(0.6)  # (within the relay's 10 requests a second per address)
        sock.settimeout(0.2)
        until = time.monotonic() + wait
        while time.monotonic() < until and len(answers) < asked:
            try:
                data, addr = sock.recvfrom(512)
            except socket.timeout:
                continue
            relay = targets.get(addr[:2])
            if relay is None or len(data) < 9 or data[:4] != RV_MAGIC or data[6] != RV_SESSION_INFO:
                continue
            try:
                r = Reader(data[7:])
                code = r.string(16)
                open_ = bool(r.u8())
                flags, viewers = (r.u8(), r.u16()) if len(r.body) - r.pos >= 3 else (None, 0)
                answers[(relay, code)] = open_, flags, viewers
            except ValueError:
                continue
    finally:
        sock.close()
    return answers


def relay_name(text: str) -> str:
    """A relay as the directory knows it: lower case, without the default port. Players write one relay several ways
    ("relay.gtmods.site:47631", "Relay.GTMods.site"; builds from 1.0.1 drop the default port themselves) and each
    browses with its own text: written one way here, a lobby is found by all of them. An [IPv6]:port keeps its port."""
    name = text.strip().lower()
    suffix = ":%d" % RELAY_PORT
    if name.endswith(suffix) and name.count(":") == 1:
        name = name[: -len(suffix)]
    return name


def make_ticket(player: str, course: str, car: str, now: float) -> str:
    """A race ticket, asked for at a race's start: "<issued ms>.<nonce>.<mac>", signed with the scores key for this player,
    track and car (the website's SpecIITicket checks it). An upload needs one, used once and older than its laps."""
    ms, nonce = str(int(now * 1000)), secrets.token_hex(16)
    message = "\n".join(("specii-ticket", ms, nonce, player, course, car)).encode()
    return f"{ms}.{nonce}.{hmac.new(SCORES_KEY.encode(), message, hashlib.sha256).digest()[:16].hex()}"


def _string(value: str) -> bytes:
    raw = value.encode("utf-8", "replace")[:255]
    return bytes((len(raw),)) + raw


class Reader:
    def __init__(self, body: bytes):
        self.body, self.pos = body, 0

    def take(self, n: int) -> bytes:
        if n < 0 or self.pos + n > len(self.body):
            raise ValueError("truncated packet")
        out = self.body[self.pos:self.pos+n]
        self.pos += n
        return out

    def u8(self) -> int:
        return self.take(1)[0]

    def u32(self) -> int:
        return struct.unpack("<I", self.take(4))[0]

    def u16(self) -> int:
        return struct.unpack("<H", self.take(2))[0]

    def string(self, maximum: int = 255) -> str:
        n = self.u8()
        if n > maximum:
            raise ValueError("string too long")
        return self.take(n).decode("utf-8", "replace")


def post_time(entry: dict) -> tuple[int, int, str]:
    """Hands a best lap to the website: the answer's kind, the time's place on its track (0: none) and a text."""
    request = urllib.request.Request(SCORES_URL, json.dumps(entry).encode(), method="POST", headers={
        "Content-Type": "application/json", "X-SpecII-Key": SCORES_KEY})
    try:
        with urllib.request.urlopen(request, timeout=3) as response:
            answer = json.load(response)
        if answer.get("held"):
            return TIME_HELD, 0, ""
        return (TIME_SAVED if answer["saved"] else TIME_SLOWER), min(int(answer["rank"]), 65535), ""
    except urllib.error.HTTPError as e:
        if e.code in (400, 422):
            try:
                return TIME_REFUSED, 0, str(json.load(e)["error"])
            except (ValueError, KeyError, TypeError):
                return TIME_REFUSED, 0, "The time was refused"
    except (OSError, ValueError, KeyError, TypeError):
        pass
    return TIME_UNAVAILABLE, 0, "The scoreboard is not available now"


def fetch_board(course: str, tune: str, car_class: str = "", drivetrain: str = "", car: str = "") -> list[dict] | None:
    """The website's leaderboard: one track's 20 fastest, or with no track the fastest of each track, of the cars asked for.
    None when it does not answer."""
    asked = (("course", course), ("tune", tune), ("class", car_class), ("drivetrain", drivetrain), ("car", car))
    query = "&".join(f"{k}={quote(v, safe='')}" for k, v in asked if v)
    try:
        with urllib.request.urlopen(BOARD_URL + ("?" + query if query else ""), timeout=3) as response:
            times = json.load(response)["times"]
        return [{"course": str(t["course"]), "course_name": str(t.get("course_name") or t["course"]),
                 "player": str(t["player"]), "car": str(t["car"]), "car_name": str(t.get("car_name") or t["car"]),
                 "time_ms": int(t["time_ms"]), "tune": int(t.get("tune") or 0) & 255, "rank": min(int(t.get("rank") or 0), 65535),
                 "class": _place(BOARD_CLASSES, t.get("class")), "drivetrain": _place(BOARD_DRIVETRAINS, t.get("drivetrain")),
                 "set_at": max(0, min(int(t.get("set_at") or 0), 0xFFFFFFFF))} for t in times]
    except (OSError, ValueError, KeyError, TypeError):
        return None


def _place(names: tuple, name) -> int:
    return names.index(name) if name in names else 0


def board_body(rows: list[dict], offset: int, details: bool = False) -> bytes:
    """A BOARD reply: u8 status (1 ok), u16 total, u16 offset, u8 count, then the rows from offset that fit: str course,
    str course name, str player, str car name, u32 time (ms), u8 tuned. The game asks again from offset + count for more.
    BOARD_DETAILS: the same, the last byte what was tuned (bits), then str car, u8 class, u8 drivetrain, u16 rank, u32 set at."""
    body = bytearray(struct.pack("<BHHB", TIME_SAVED, min(len(rows), 65535), min(offset, 65535), 0))
    count = 0
    for row in rows[offset:offset + 255]:
        encoded = (_string(row["course"][:40]) + _string(row["course_name"][:50]) + _string(row["player"][:16]) +
                   _string(row["car_name"][:60]) + struct.pack("<IB", row["time_ms"], row["tune"] if details else 1 if row["tune"] else 0))
        if details:
            encoded += _string(row["car"][:64]) + struct.pack("<BBHI", row["class"], row["drivetrain"], row["rank"], row["set_at"])
        if len(body) + len(encoded) + 14 > REPLY_LIMIT:
            break
        body += encoded
        count += 1
    body[5] = count
    return bytes(body)


def watchable(row: dict) -> bool:
    """Whether the lobby's race can be watched now."""
    both = SPECTATING_ALLOWED | SPECTATING_NOW
    return bool(row["racing"]) and (row.get("flags") or 0) & both == both


def racing_byte(row: dict) -> int:
    """A LISTINGS row's racing byte: 0 waiting (games before spectators read anything else as racing), 1 racing, 3 racing and
    can be watched."""
    return (3 if watchable(row) else 1) if row["racing"] else 0


def spectating(row: dict) -> dict:
    """The website's fields: spectating_allowed is None while unknown (the relay has not answered, or carries no spectators)."""
    flags, can = row.get("flags"), watchable(row)
    link = GAMES[row["game"]][1] + "://join/" + row["code"] + "?server=" + quote(row["relay"], safe="") + "&watch=1"
    return {"spectating_allowed": None if flags is None else bool(flags & SPECTATING_ALLOWED), "watchable": can,
            "spectators": row.get("spectators", 0), "watch_link": link if can else None}


class Directory:
    def __init__(self):
        self.lock = threading.RLock()
        self.rows: dict[tuple[str, str], dict] = {}
        self.secret = secrets.token_bytes(32)
        self.rate: dict[str, tuple[float, int]] = {}
        self.times_rate: dict[str, tuple[float, int]] = {}
        self.tickets_rate: dict[str, tuple[float, int]] = {}
        self.posting = threading.BoundedSemaphore(4)  # best laps on their way to the website at once
        self.boards_rate: dict[str, tuple[float, int]] = {}
        self.parts_rate: dict[str, tuple[float, int]] = {}
        self.boards: dict[tuple[str, ...], tuple[float, list[dict]]] = {}  # what was asked (fetch_board's): (when, rows)
        self.fetching = threading.Lock()  # one leaderboard asked of the website at a time

    def check_sessions(self):
        """Hides the lobbies whose relay says their session closed (and shows one again when it says open)."""
        with self.lock:
            now = time.time()
            rows = [k for k, v in self.rows.items() if now - v["updated"] < TTL]
        answers = check_sessions(rows)
        with self.lock:
            for key, (open_, flags, viewers) in answers.items():
                row = self.rows.get(key)
                if row is None:
                    continue
                if not open_ and not row.get("closed"):
                    print(f"lobby {key[1]} on {key[0]}: its relay session is closed, hidden", flush=True)
                row["closed"] = not open_
                row["flags"], row["spectators"] = flags, viewers

    def checking(self):
        while True:
            time.sleep(CHECK_EVERY)
            try:
                self.check_sessions()
            except Exception as e:  # (never stops listing lobbies)
                print(f"session check failed: {e!r}", flush=True)

    def board(self, *key: str) -> list[dict] | None:
        """A leaderboard from the cache, or the website's when the cache has none newer than BOARD_TTL."""
        with self.lock:
            kept = self.boards.get(key)
        if kept and time.time() - kept[0] < BOARD_TTL:
            return kept[1]
        with self.fetching:
            with self.lock:
                kept = self.boards.get(key)
            if kept and time.time() - kept[0] < BOARD_TTL:
                return kept[1]
            rows = fetch_board(*key)
            if rows is None:
                return kept[1] if kept else None  # (an older one rather than none)
            with self.lock:
                if len(self.boards) > 512:
                    self.boards.clear()
                self.boards[key] = (time.time(), rows)
            return rows

    @staticmethod
    def _host(addr) -> str:
        return addr[0]

    def _cookie(self, addr, bucket: int) -> int:
        payload = (self._host(addr) + ":" + str(addr[1]) + ":" + str(bucket)).encode()
        return int.from_bytes(hmac.new(self.secret, payload, hashlib.sha256).digest()[:8], "little")

    def _valid_cookie(self, addr, cookie: int) -> bool:
        bucket = int(time.time() // 30)
        return any(hmac.compare_digest(struct.pack("<Q", cookie), struct.pack("<Q", self._cookie(addr, b)))
                   for b in (bucket, bucket - 1))

    @staticmethod
    def _packet(kind: int, cookie: int, body: bytes = b"") -> bytes:
        return MAGIC + bytes((VERSION, kind)) + struct.pack("<Q", cookie) + body

    def _reply(self, sock, addr, kind: int, cookie: int, body: bytes = b""):
        sock.sendto(self._packet(kind, cookie, body), addr)

    def _limited(self, addr) -> bool:
        key = self._host(addr)
        now = time.monotonic()
        then, count = self.rate.get(key, (now, 0))
        if now - then >= 1:
            then, count = now, 0
        count += 1
        self.rate[key] = (then, count)
        if len(self.rate) > 8192:
            self.rate = {k: v for k, v in self.rate.items() if now - v[0] < 60}
        return count > 30

    def _counted(self, table: str, limit: int, addr) -> bool:
        """Counts one more from the address in a minute's table; true when the minute already had `limit`."""
        key, now = self._host(addr), time.monotonic()
        with self.lock:
            rows = getattr(self, table)
            then, count = rows.get(key, (now, 0))
            if now - then >= 60:
                then, count = now, 0
            rows[key] = (then, count + 1)
            if len(rows) > 8192:
                setattr(self, table, {k: v for k, v in rows.items() if now - v[0] < 60})
        return count >= limit

    def _times_limited(self, addr) -> bool:
        return self._counted("times_rate", TIMES_PER_MINUTE, addr)

    def _submit_time(self, r: Reader, addr) -> tuple[int, int, str]:
        entry = {"player": r.string(32), "name": r.string(16),  # (as signed: the website trims it)
                 "disc": r.string(80), "course": r.string(40),
                 "car": r.string(64), "time_ms": r.u32(), "version": r.string(40), "ticket": r.string(100)}
        count = r.u8()
        if count > MAX_LAPS:
            raise ValueError("too many laps")
        entry["laps"] = [r.u32() for _ in range(count)]
        entry["signature"] = r.string(64)
        entry["tune"] = r.u8()
        if not SCORES_KEY:
            return TIME_UNAVAILABLE, 0, "The scoreboard is not available now"
        if self._times_limited(addr):
            return TIME_UNAVAILABLE, 0, "Too many times sent: try again in a minute"
        if not self.posting.acquire(blocking=False):
            return TIME_UNAVAILABLE, 0, "The scoreboard is busy: try again"
        try:
            return post_time(entry)
        finally:
            self.posting.release()

    def handle(self, sock, data: bytes, addr):
        if len(data) < 14 or data[:4] != MAGIC or data[4] != VERSION:
            return
        kind = data[5]
        cookie = struct.unpack("<Q", data[6:14])[0]
        if kind not in (PUBLISH, WITHDRAW, BROWSE, SUBMIT_TIME, TICKET_REQUEST, BOARD_REQUEST):
            return
        if self._limited(addr):
            return
        if not self._valid_cookie(addr, cookie):
            challenge = self._cookie(addr, int(time.time() // 30))
            self._reply(sock, addr, CHALLENGE, challenge, bytes((kind,)))
            return
        try:
            r = Reader(data[14:])
            if kind == PUBLISH:
                relay = relay_name(r.string(96))
                code = r.string(16).strip().upper()
                name = r.string(32).strip()
                disc = r.string(80).strip()
                track = r.string(80).strip()
                track_name = r.string(96).strip()
                count = r.u8()
                if count < 1 or count > 16:
                    raise ValueError("invalid player count")
                players = []
                for _ in range(count):
                    players.append({"name": r.string(32).strip(), "position": r.u8(), "lap": r.u8()})
                limit = r.u8()
                racing = bool(r.u8())
                game = optional_game(r)
                if not relay or len(code) < 4 or len(code) > 16 or not disc or not 2 <= limit <= 16:
                    raise ValueError("invalid lobby")
                key = (relay, code)
                now = time.time()
                with self.lock:
                    old = self.rows.get(key)
                    if old and now - old["updated"] < TTL and old["owner"] != self._host(addr):
                        self._reply(sock, addr, ERROR, cookie, _string("Lobby code is already listed"))
                        return
                    self.rows[key] = {
                        "closed": bool(old and old.get("closed")),  # (until its relay says otherwise)
                        "flags": old.get("flags") if old else None, "spectators": old.get("spectators", 0) if old else 0,  # (the same)
                        "relay": relay, "code": code, "name": name or "Lobby", "disc": disc,
                        "track": track, "track_name": track_name, "players": players,
                        "player_limit": limit, "racing": racing, "game": game, "owner": self._host(addr), "updated": now,
                    }
                    if len(self.rows) > MAX_LOBBIES:
                        oldest = min(self.rows, key=lambda k: self.rows[k]["updated"])
                        self.rows.pop(oldest, None)
                self._reply(sock, addr, ACK, cookie)
            elif kind == TICKET_REQUEST:
                player, course, car = r.string(32), r.string(40), r.string(64)
                if not SCORES_KEY or self._counted("tickets_rate", TICKETS_PER_MINUTE, addr):
                    self._reply(sock, addr, TICKET, cookie, bytes((TIME_UNAVAILABLE,)) + _string(""))
                else:
                    self._reply(sock, addr, TICKET, cookie, bytes((TIME_SAVED,)) + _string(make_ticket(player, course, car, time.time())))
            elif kind == BOARD_REQUEST:
                # str course ("": the fastest of each track), u8 tune (0 both, 1 stock, 2 tuned), u16 offset; then from games that
                # read BOARD_DETAILS u8 1, u8 class, u8 drivetrain, str car (the others' requests are zeros from there on)
                course, tune, offset = r.string(40).strip(), r.u8(), r.u16()
                details = r.pos < len(r.body) and r.u8() == 1
                car_class, drivetrain, car = (r.u8(), r.u8(), r.string(64).strip()) if details else (0, 0, "")
                if tune >= len(BOARD_TUNES) or car_class >= len(BOARD_CLASSES) or drivetrain >= len(BOARD_DRIVETRAINS):
                    raise ValueError("invalid board")
                key = (course, BOARD_TUNES[tune], BOARD_CLASSES[car_class], BOARD_DRIVETRAINS[drivetrain], car)
                with self.lock:
                    part = offset > 0 and key in self.boards
                limited = self._counted("parts_rate", BOARD_PARTS_PER_MINUTE, addr) if part else self._counted("boards_rate", BOARDS_PER_MINUTE, addr)
                rows = None if limited else self.board(*key)
                answer = BOARD_DETAILS if details else BOARD
                if rows is None:
                    self._reply(sock, addr, answer, cookie, struct.pack("<BHHB", TIME_UNAVAILABLE, 0, 0, 0))
                else:
                    self._reply(sock, addr, answer, cookie, board_body(rows, offset, details))
            elif kind == SUBMIT_TIME:
                status, rank, text = self._submit_time(r, addr)
                self._reply(sock, addr, TIME_RESULT, cookie, struct.pack("<BH", status, rank) + _string(text[:120]))
            elif kind == WITHDRAW:
                relay, code = relay_name(r.string(96)), r.string(16).strip().upper()
                with self.lock:
                    old = self.rows.get((relay, code))
                    if old and old["owner"] == self._host(addr):
                        self.rows.pop((relay, code), None)
                self._reply(sock, addr, ACK, cookie)
            else:
                relay, disc, offset = relay_name(r.string(96)), r.string(80).strip(), r.u16()
                game = optional_game(r)
                with self.lock:
                    now = time.time()
                    self.rows = {k: v for k, v in self.rows.items() if now - v["updated"] < TTL}
                    rows = [v for v in self.rows.values() if (not relay or v["relay"] == relay) and
                            (not disc or v["disc"] == disc) and v["game"] == game and not v.get("closed")]
                rows.sort(key=lambda x: (x["racing"], x["name"].casefold(), x["code"]))
                total = len(rows)
                page = rows[offset:offset + PAGE_SIZE]
                body = bytearray(struct.pack("<HHB", min(total, 65535), min(offset, 65535), len(page)))
                actual = 0
                for row in page:
                    encoded = (_string(row["relay"][:64]) + _string(row["code"][:16]) + _string(row["name"][:32]) +
                               _string(row["track"][:40]) + _string(row["track_name"][:50]) +
                               bytes((len(row["players"]), row["player_limit"], racing_byte(row))))
                    if len(body) + len(encoded) + 14 > REPLY_LIMIT:
                        break
                    body += encoded
                    actual += 1
                body[4] = actual
                self._reply(sock, addr, LISTINGS, cookie, bytes(body))
        except (ValueError, IndexError, struct.error):
            self._reply(sock, addr, ERROR, cookie, _string("Invalid directory request"))

    def snapshot(self, query: dict) -> dict:
        relay = relay_name(query.get("relay", [""])[0])
        disc = query.get("disc", [""])[0].strip()
        game = query.get("game", [""])[0].strip().lower()  # "" or "all": every game's
        if game == "all":
            game = ""
        try:
            offset = max(0, int(query.get("offset", ["0"])[0]))
            limit = min(PAGE_SIZE, max(1, int(query.get("limit", [str(PAGE_SIZE)])[0])))
        except ValueError:
            offset, limit = 0, PAGE_SIZE
        with self.lock:
            now = time.time()
            self.rows = {k: v for k, v in self.rows.items() if now - v["updated"] < TTL}
            rows = [dict(v) for v in self.rows.values() if (not relay or v["relay"] == relay) and
                    (not disc or v["disc"] == disc) and (not game or v["game"] == game) and not v.get("closed")]
        rows.sort(key=lambda x: (x["racing"], x["name"].casefold(), x["code"]))
        total = len(rows)
        public = [{k: v for k, v in row.items() if k not in ("owner", "updated", "players", "game", "closed", "flags", "spectators")} | {
            "players": [{"name": p["name"], "position": p["position"] or None, "lap": p["lap"] or None}
                        for p in row["players"]],
            "player_count": len(row["players"]), "game": GAMES[row["game"]][0], "game_id": row["game"],
            "join_link": GAMES[row["game"]][1] + "://join/" + row["code"] + "?server=" + quote(row["relay"], safe="")} | spectating(row)
                  for row in rows[offset:offset+limit]]
        return {"game": GAMES.get(game, ("Unknown game",))[0] if game else "All games", "lobby_count": total,
                "player_count": sum(len(row["players"]) for row in rows),
                "watchable_count": sum(watchable(row) for row in rows), "spectator_count": sum(row.get("spectators", 0) for row in rows),
                "offset": offset, "limit": limit, "lobbies": public}


directory = Directory()


class UdpServer(socketserver.ThreadingMixIn, socketserver.UDPServer):
    allow_reuse_address = True
    daemon_threads = True
    address_family = socket.AF_INET6

    def server_bind(self):
        if self.address_family == socket.AF_INET6:
            self.socket.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
        super().server_bind()

    def __init__(self, address, handler):
        super().__init__(address, handler)


class UdpHandler(socketserver.BaseRequestHandler):
    def handle(self):
        data, sock = self.request
        directory.handle(sock, data, self.client_address)


class HttpHandler(http.server.BaseHTTPRequestHandler):
    server_version = "GT4RDirectory/1"

    def log_message(self, fmt, *args):
        return

    def do_OPTIONS(self):
        self.send_response(204)
        self.send_header("Access-Control-Allow-Origin", ALLOW_ORIGIN)
        self.send_header("Access-Control-Allow-Methods", "GET, OPTIONS")
        self.send_header("Access-Control-Allow-Headers", "Content-Type")
        self.send_header("Access-Control-Max-Age", "600")
        self.end_headers()

    def do_GET(self):
        parsed = urlparse(self.path)
        if parsed.path == "/healthz":
            payload = {"ok": True, "service": "gt4r-directory"}
        elif parsed.path in ("/api/v1/lobbies", "/api/v1/stats"):
            query = parse_qs(parsed.query)
            if parsed.path.endswith("/stats"):
                query.setdefault("game", [DEFAULT_GAME])  # (SpecII's page and bot read it: SpecII's alone unless asked)
            payload = directory.snapshot(query)
            if parsed.path.endswith("/stats"):
                payload = {k: payload[k] for k in ("game", "lobby_count", "player_count", "watchable_count", "spectator_count")}
        else:
            self.send_error(404)
            return
        body = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Access-Control-Allow-Origin", ALLOW_ORIGIN)
        self.end_headers()
        self.wfile.write(body)


def main():
    try:
        udp = UdpServer(("::", PORT), UdpHandler)
    except OSError:
        UdpServer.address_family = socket.AF_INET
        udp = UdpServer(("0.0.0.0", PORT), UdpHandler)
    threading.Thread(target=udp.serve_forever, daemon=True).start()
    threading.Thread(target=directory.checking, daemon=True).start()
    server = http.server.ThreadingHTTPServer((HTTP_HOST, HTTP_PORT), HttpHandler)
    print(f"directory UDP :{PORT}; website API http://{HTTP_HOST}:{HTTP_PORT}/api/v1/stats", flush=True)
    try:
        server.serve_forever()
    finally:
        server.shutdown()
        udp.shutdown()
        udp.server_close()


if __name__ == "__main__":
    main()
