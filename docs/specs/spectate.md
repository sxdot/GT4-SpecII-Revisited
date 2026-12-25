# Watching online races

A spectator sees a race of a lobby they are not in. They take no place on the grid, in the lobby or in the race's session: they
only talk to the relay server, and what they do (join late, leave, lose their connection, run slowly) cannot reach the race.
Only a lobby hosted through a relay server can be watched; a local network's or an address's cannot.

## What travels

| Who | Sends |
|---|---|
| Guests | nothing more than without spectators |
| Host, nobody watching | nothing more: whether the lobby can be watched rides in padding its keepalives have anyway |
| Host, somebody watching | the race's laps when they change (a small note), once the list of cars, and one copy of the cars the relay does not carry itself, about ten times a second. The same for one spectator as for thirty |
| Relay | to each spectator each car's newest state about ten times a second (five from nine cars on) |

Players without a direct link race through the relay, so it already has their cars: it copies them (`Hub::forwarded`, after the
datagram went on to its player). It tells the host once a second which cars it sees; the host sends the others.

The spectator's picture runs a second behind the newest state it has (`Spectator::kDelayMs`), so an uneven connection does not
show. Between states the cars are carried on by the same prediction as in a race (`NetField`).

Measured in a two-player race at Tsukuba (UDP payload, two copies on one machine):

| Each second | Nobody watching | Watched |
|---|---|---|
| Host, players linked directly | about 60 kbit | about 72 kbit, 13 of them for spectators |
| Host, players through the relay | about 65 kbit | about 65 kbit, 0.2 of them for spectators |
| Guest, either way | about 60 / 65 kbit | the same |

The host's part grows with the cars the relay does not see (6 to 9 kbit/s a car), not with the spectators.

`tests/test_net_spectate.cpp` (`net_spectate_upload`) measures the racers' upload with nobody, one and eight watching; with
`GT4R_NET_TRAFFIC=1` a race logs what its machine sends every five seconds.

## Messages

The numbers and layouts are at the top of the engine's `src/net/spectate.h` (added by `patches/engine/zzz-spectate.patch`).
The card (`net::WatchCard`: disc, course, rules, each car's player and choice) and the note (`net::WatchNote`: each car's laps,
lap times and finish) are the game's own; the relay passes them on unread.

Limits at the relay: 32 spectators a race, 8 from one address, 400 in all, 20 Mbit/s for all of them. Over the last they miss
feeds; the races' traffic is not held to it. A spectator is forgotten 15 s after its last word.

## Older games and relays

* An older game races, hosts and lists as before. A lobby it hosts cannot be watched: its keepalives do not say it may.
* A guest with an older game can be in a race that is watched: it sends what it always sent.
* A relay without this answers nothing to a spectator, who is told so after six seconds. The host's extra bytes are padding to it.
* A race on another disc cannot be watched. A mod car the spectator lacks is fetched as in a lobby; one that cannot be had is
  shown as its donor, or as another car.

## In the game

* The host's **Spectators** option (lobby options; `[online] spectators`, on unless changed) allows them. Turned off, spectators are
  sent away and the lobby cannot be watched.
* In **Internet Lobbies** a race that can be watched says so; choosing it asks **Watch this race?**. While a lobby has no race on, the
  spectator waits for the next one. A lobby that is waiting is joined, as before.
* `--watch <code>` and links of the form `gt4specii://join/<CODE>?server=<relay>&watch=1` open a race to watch. An older game
  reads that link as a plain join link.
* In the race: L1 / R1 (or Up / Down) change the car, Cross or Triangle the view (the replay's TV cameras, or a chase view), Square
  hides the hints, Start asks to leave. It opens on the TV cameras, the leader first.

## Where it is

| | |
|---|---|
| `patches/engine/zzz-spectate.patch` | the messages, the relay's side (`spectate::Hub`), the session's traffic count |
| `src/gt4r/net/spectate.*` | the card and the note, the host's side (`WatchHost`), the spectator's client (`Spectator`) |
| `src/gt4r/net/net_race.*` | a race whose cars come from a `Spectator` (`watching()`) |
| `src/gt4r/race/race_flow.*` | a race's flow taken up in the middle (`enter`, `enter_car`) |
| `src/gt4r/app/screen_race.cpp` | the spectator's race screen (`spectating()`) |
| `src/gt4r/app/screen_online_lobby.cpp` | the option, the question, the wait |
| `server/gt4r-directory` | which lobbies can be watched, for the game's list and the website |
