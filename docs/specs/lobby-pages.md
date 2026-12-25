# The online lobby on the game's own menus

The online battle's lobby as pages of a menu project of ours (`src/gt4r/menu/projects/lobby`: a layout and an Adhoc script),
run in a menu runtime with the player's disc's pictures, fonts and sounds, as the leaderboard is ([scoreboard.md](scoreboard.md)).
What the lobby is and does is in [net.md](net.md) "The lobby"; nothing of that changes: the same protocol, records, rules and
race launch, so it meets players on 1.1.1.

## Design

The model is the disc's own `online` project (GT4's Online Public Beta): `PregridRoot` (the room), `HomeRoot` (the first page),
`LobbyRoot` and `ChatRoot` (the lists), `CarRoot` (the cars). Their layouts and scripts are not copied: ours are written new and
load the pictures from the disc at run time (`context.loadGpb`).

| Part | Where |
|---|---|
| The lobby's logic: session, records, rules, readiness, start, chat, directory, config | `app/screen_online_lobby.cpp`, `net/lobby.*`, the engine's `app/online_lobby.*` (unchanged) |
| What the pages show: named texts, numbers and lists of rows, taken from that logic each picture | `OnlineLobbyScreen::face_view()` fills a `menu::LobbyView` |
| The script's side: `main::lobby` (read a text, a number, a row; `act(...)`) | `menu/lobby_page.*` (no app, network or disc in it: tested alone) |
| The pages: layout, focus, keys, dialogs, sounds, transitions | `projects/lobby/lobby.mproject` (written by `tools/lobby-layout.py`), `lobby.ad` |
| The runtime, painter, keys, pointer | `app/lobby_face.*` |

- The script holds no lobby state. It shows `main::lobby` and sends back what the player did; the lobby acts as it does for its
  own pages and the next view shows the outcome. One root holds every page (first page, lists, room, cars) with one choice box, one
  question, one typing box and one message line; another page is the same root opened again, with the game's own transition. Each list has a serial, so a page fills again only what changed.
- `lobby_update` runs every picture whatever the pages do: the network never waits for a script, and a script never waits for it.
- **Fallback.** When a picture pack is missing or a script stops at an error, the face is dropped and the lobby's own pages go on
  in the same session, on the page it was at (a car picker open then is closed). `GT4R_LOBBY_PAGES=0` starts with them.
- **Wide screens.** The pages are 640 x 480 and laid out as wide as the screen (up to 240 units more on each side: 21:9):
  a widget's `wide_x` and `wide_w` say how it follows (`menu/wide_page.h`; `wide()` in `tools/lobby-layout.py`). The list's own
  places are the script's, from the root's `wide_side`.
- `GT4R_MENU_PROJECTS=<folder>` reads our projects' files from a folder in place of the embedded ones (a script tried without a build).

### What stays native, and why

| Part | Why | What shows |
|---|---|---|
| Text entry (codes, names, addresses, chat, search) | The program's input face needs the console's keyboard library; the engine's already takes a real keyboard, the pad, touch and a headset | The script's dialog shows the text as it is typed; the on-screen keyboard opens over it where there is no real one: the engine's keys, drawn as the game's name entry (menu/keyboard_look.h, app/game_keyboard.h; GT4R_GAME_KEYBOARD=0 for the engine's own) |
| Course photo, map and lap length | They come from the course files and a movie-like still pack, which no menu face reads | Drawn by the app into the script's own faces (`MenuPainter::course_map`) |
| Clipboard, join links, Discord | System services | The question is the script's dialog |
| The race and its pages | Not the lobby | Unchanged |
| 3D cars | The menus' own `CarFace` takes a car of the disc by its number: no mod cars, garage cars or six at once | The app's car preview (`CarPreview3D`), into the script's faces the same way |

## Checklist

Every page, option, button, state and message of the lobby as it was at `d1a366f6`. **Script**: on the new pages.
**Native**: drawn or read by the app inside them. **Left**: only on the old pages.

### First page

| What | Now |
|---|---|
| Create a session (asks for a relay server when none is set) | Script |
| Browse internet lobbies, with the count or the error | Script |
| Join with a code: edit, then join | Script, typing native |
| Host by address, UDP port shown | Script (under Local Network) |
| Join by address: edit, then join | Script, typing native |
| Name; relay server | Script, typing native |
| Lobbies found on the local network: name, players, racing | Script (under Local Network) |
| Back; the note on codes and direct connections | Script |
| Circle on a join row: edit without joining | Script (Square) |
| Opened by `--host`, `--join`, a join link, Discord | Unchanged logic; the room opens |
| "Join session ...?": another relay's name, "You leave the session you're in now", join / stay / cancel | Script dialog |
| Messages: cannot create / join / host, host refused (full, racing, starting, version, disc), disconnected, left, update needed | Script message line |
| No online races on this disc | Script not started: the old page says it |

### Internet lobbies

| What | Now |
|---|---|
| Name, track, players of limit, waiting or racing | Script |
| Refresh, more lobbies (next page), back | Script |
| Number of lobbies and the relay asked; none found; directory not reached | Script |

### The room

| What | Now |
|---|---|
| Hosting / joined, port, ping | Script |
| Session code, "Getting a code...", copy | Script |
| Players: name, paint, car, "Garage:", choosing, joining, blocked | Script |
| HOST / Ready / Waiting | Script (GT4's grid lights and a word) |
| Link: P2P, relay, host, ms; red past the ghost limit | Script |
| "!" on a player with warnings (host), and the warnings | Script (row, and the remove dialog) |
| CPU cars in the grid | Script |
| Up to 16 players and 32 cars | Script, one scrolling list |
| Course, laps, rules, your car, color, car settings | Script (GT4's bar) |
| Your car in 3D | Native in a script face |
| Course photo in the room | Moved: one press away, on the course's page |
| Ready / Unready; Start race / Cancel start, the relay's queue text | Script (GT4's round button) |
| Why you cannot be ready, why the race cannot start, "! Not allowed in this lobby" | Script |
| Remove a player, asked twice | Script (the player's menu, then a dialog) |
| Leave | Script, asks first |
| Status messages (joined, left, link kind, removed, code copied, left out of a race, race could not start ...) | Script message line |

### Rules (host changes, guests read)

| What | Now |
|---|---|
| Lobby name; public or private | Script, typing native |
| Course; laps 1 to 99; ghost cars; tire wear; boost | Script |
| Player limit 2 to 16; CPU cars 0 to 32 less the limit | Script |
| Power limit 0 to 1500 PS by 25, in the player's unit | Script |
| Garage cars; nitrous; any car or favorites; CPU tires | Script |
| Allowed tires: 13 kinds, allow all, "On your car", "Not for your car", the note on dirt and snow | Script |
| CPU cars' lineup: each one's car and paint; guests see it, "Loading..." | Script |
| "Your car is allowed" or why not | Script |

### Your car

| What | Now |
|---|---|
| Change car | Script |
| The next or last garage or favorite car by left / right on the car's row | Left: the picker's Garage and Favorites lists |
| Color; tires the host allows; transmission; ASM; TCS | Script |
| Not while ready; garage car's color and tires fixed | Script |

### Course choice

| What | Now |
|---|---|
| Every course, Valencia too, the chosen one marked, "n of N" | Script |
| Photo, map, logo, length in km and miles | Native in a script face; texts script |
| The strip of small photos | Left: a list of names, the photo of the one under the cursor |
| Filter (all, short, medium, long, with photo, no photo), sort (default, name, length both ways), clear | Script |
| L1 / R1 by a page | Script |
| No course matches | Script |

### The car picker (yours and the CPU cars')

| What | Now |
|---|---|
| Makers with logo, country (its letters) and number of cars; a maker's cars | Script |
| The countries' flags | Left |
| Lists: garage, find, fastest, rally, favorites, recent, every car | Script |
| Find: name, sort (name, fastest, slowest), power, drivetrain, race cars only, clear, count | Script, typing native |
| Colors with names and chips | Script |
| 3D car, power, top speed, class, year, drivetrain, torque, weight | Native in a script face; texts script |
| Performance bars (estimated) | Script |
| Favorite on / off, garage cars too | Script |
| Only cars the lobby allows | Script |
| Closes when the lobby ends or the race starts | Unchanged logic |

### View cars and track

| What | Now |
|---|---|
| Everyone's car in 3D, six a page: name, state, car, power, top speed, weight, paint, gearbox, aids | Script |
| The track: photo, map, length, laps and every rule, players, CPU cars, your car | Script, pictures native |
| Host changes the course from there | Script |

### Chat

| What | Now |
|---|---|
| The last 50 messages, scrolled | Script (always in the room, as in GT4) |
| Quick messages; typed messages | Script; typing native |
| Unread count and preview | Not needed: the log is always shown |
| "Too fast", "not connected" | Script message line |

### Behind the pages (unchanged)

Private hides from the list and the local network; a guest's tires follow the host's rule; a car that breaks the rules stops
being ready; mod cars download on their own, with their progress as the car's reason; Discord presence; music kept across races;
`[online]` in config.ini; `GT4R_LOBBY_CODEFILE`; back from the race to the room.
