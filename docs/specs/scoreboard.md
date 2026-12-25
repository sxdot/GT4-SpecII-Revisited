# Online scoreboard

Settings > Disc & saves > Online scoreboard (on by default; the game still asks before each upload, and Off stops it). After a race the game asks whether to upload the run's best
lap; the 20 fastest of each track are at https://gtmods.site/gt4-re-specii/leaderboards. Code: `src/gt4r/app/scoreboard.*`
(when to ask), `src/gt4r/net/time_upload.*` (the messages, the signature), `server/gt4r-directory` (the lobby directory, which
hands laps to the website), and in GT Mod Manager's repository `server/internal/api/specii_times.go` and
`server/internal/database/specii_times.go` (the checks and the board).

## Cars, stock and tuned

Only the disc's own cars go on the board: Spec II's, and the PSP cars patch's. Mod cars, the hybrids GT Mod Manager makes
(mod cars of their own) and any mod that changes cars' data or courses are left out, by the game and by the website (which
knows the disc's cars). Tuned cars are welcome and marked: the game compares the car as the race ran it with the car as sold
(`sim::stock_car`) and sends three bits, its setup (settings), its parts other than tires, and its tires (an Arcade race's
tire choice too); the driving aids and the wheels' look do not count. A player has a stock and a tuned entry for each track
and car, so a tuned lap never takes the place of a stock one; the board shows Stock or Tuned (what was changed on hovering)
and filters by it.

## What makes a time hard to make up

The game's source is public and runs on the player's computer, so nothing it sends can be proven true: a determined person can
change the game. These checks make a made-up time slow and difficult to send, and easy to catch.

| Check | Where | Stops |
|---|---|---|
| **No public way in.** The website takes times only from the lobby directory on its own machine, with a secret key. | website | posting to the website's API directly |
| **Return-routability cookie.** The directory answers only an address that proved it receives its replies. | directory | forged sender addresses, floods |
| **Race ticket.** At a run's start the game asks the directory for a ticket, signed by the server with the player, track and car. An upload needs its run's ticket: from the server, for that player, track and car, under a day old, used once. | directory, website | sending a time without running a race in the game, sending one race's time twice, a time on a track or car the race was not |
| **The race took as long as its laps.** The server's clock from the ticket to the upload must cover every lap claimed. | website | uploading a 1-minute lap a few seconds after starting |
| **The whole run.** Every lap of the run is sent; the best must be one of them and each a sane lap time (10 s to 1 h). | game, website | a best lap that is not one of the run's |
| **Official builds only.** Builds from GitHub Actions sign each upload with a key given by a repository secret (`GT4R_SCORES_SIGNING_KEY`, `cmake/scores_key.cmake`); the website checks it (`SPECII_BUILD_KEYS`, several allowed so a leaked key can be retired). Other builds do not offer uploads. | game, website | scripts and builds of one's own |
| **Speed limits.** From each track's length (read from the disc): an average above 480 km/h is refused; above 340 km/h held. | website | impossible times |
| **Record jumps held.** A time more than 2 % under the track's record is held. | website | a made-up time that is merely plausible taking the top spot unseen |
| **Review queue.** Held times show nowhere until an administrator approves them; they see the run's laps and how long the race took, and can approve, reject or ban. | website | the above, by a person |
| **Spec II discs and cars.** Any Spec II image the game starts (v1.10 made from the USA Online Beta, with or without the PSP cars patch; the disc's fingerprint is kept with the time), its own tracks and cars; no mod that changes cars' data or courses; no B-spec, no computer-driven laps, no license tests or missions. | game, website | laps from modified games |
| **Bans and limits.** Administrators remove times and ban a game (its random id) under any name; 20 uploads and 20 tickets a minute per address. | website, directory | repeat offenders, floods |

## What it does not stop

- **Someone who takes the key out of an official build** (it is scrambled, not hidden: a program has to be able to read its
  own key) and waits out each race in real time can still send a plausible time. The speed checks, the record hold and the
  review queue are what catch that. A key known to leak is retired by building with a new secret and removing the old key
  from `SPECII_BUILD_KEYS`.
- **A modified game** that really drives (a stronger car than the data says, or a slower clock) produces laps that pass every
  check. Only checking a replay of the lap would catch that.
- **Names are not accounts**: anyone may upload under another's name.

A replay check (the game uploads its replay of the best lap, which the website keeps for anyone to watch, or replays itself)
is the step that would close most of these.

## Seeing the times in the game

The first row of the Revisited menu's Leaderboard opens a page of the game's own menus (`src/gt4r/app/screen_leaderboard.cpp`): a menu project of
ours, `src/gt4r/menu/projects/leaderboard`, whose layout (`.mproject`) and Adhoc script (`.ad`, compiled to `.adc`) are embedded in
the program and run by the menu runtime (docs/formats/script.md) beside the disc's projects. Its pictures, fonts, cursor and sounds
are the open disc's: the `ranking` project's (the game's own online ranking) and the Options pages'. The script asks
`main::leaderboard` (`src/gt4r/menu/leaderboard_page.h`) for everything it shows. After a change to the script run
`tools/build-menu-projects.sh`; a test fails when the compiled one is out of date.

Gran Turismo mode's map has a place for it too, between the License Center and the Beginner Events (`src/gt4r/menu/map_leaderboard.h`):
added to the map's layout as it loads, with the disc's `race/trophy.mdl` as its icon. The title's list has it as *Leaderboards* under
*Gran Turismo Mode* (`src/gt4r/menu/title_page.h`). Leaving the page comes back to where it was opened.

It has the website's filters (track, car class, drivetrain, car, tuning), columns (place, track, time, driver, car, class,
drivetrain, tuning, date) and sorting. With no track it lists each track's fastest lap (the website: each track's 20), a track
chosen its 20. The tracks and cars offered are the disc's. A time chosen on a track shows that car's times alone; its line at the
bottom has what was tuned and the gap to the fastest. The administrators' tools stay on the website.

Settings > Leaderboard lists the times plainly too, by stock and tuned alone, with the page above as its first row; the row is left
out when the page cannot be shown (a disc without those pictures, a script error, which gt4r.log tells). Without a Spec II disc it
asks for one.

The times come from the lobby directory (`net::BoardQuery`): a BOARD_REQUEST (12) with the track (empty: the fastest of each
track), which cars (0 both, 1 stock, 2 tuned), the row to start from, and then a 1, the class, the drivetrain and the car's label.
The directory takes them from the website's `GET /api/v1/specii/times` (kept 30 s per question, at most 60 questions a minute from
an address, a list's further parts not counted) and answers BOARD_DETAILS (14): u8 status (1 ok, 4 not available), u16 rows in all, u16 first row, u8 rows here, then
each row's track, track name, player, car name, time (u32 ms), what was tuned (u8), car label, class (u8), drivetrain (u8), place
(u16) and date (u32, Unix time). A directory from before the filters answers BOARD (13), the same up to the tuning, for every class,
drivetrain and car: the page then leaves those columns empty and says so when one of those filters is set. An answer stays under
1200 bytes, so a list comes in as many answers as it needs, each asked from the last one's end. The game has no HTTPS or JSON of its
own, which is why the directory does the asking.
