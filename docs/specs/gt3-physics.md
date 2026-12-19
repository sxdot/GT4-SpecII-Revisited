# Gran Turismo 3's physics on Gran Turismo 4's cars (ours)

`sim::Session::Options::physics = Physics::Gt3` steps the cars with the shared engine's Gran Turismo 3
vehicle step (`engine/gt3r/src/sim/exact`) where Gran Turismo 4's ported routines run otherwise
([physics.md](physics.md) §8). It is not part of the original game. The default, `Physics::Gt4`, leaves
the session exactly as it is: no routine of the Gran Turismo 4 path changes, and every check against
the program still applies to it. A Prologue disc always runs its own step.

## What runs where

| Part | Under Physics::Gt3 |
|---|---|
| Spec, equipment, settings | Gran Turismo 4's (`build_spec`), as under Gt4 |
| Parameter block | The engine's converter (`ex::convert_params`, 0x1DBFD8) from `core_spec` (the engine curve thinned to 16 points, 7 gears at most), with the car's condition block. Gran Turismo 4's block is still built (the session's set-up and its bookkeeping read it) |
| Program tables | Gran Turismo 3's own (NTSC-U, `program_tables.h`): no Gran Turismo 3 disc needed |
| Set-up and start place | Gran Turismo 4's (`rules::car_setup`: the pose, the grid, a rolling start's speed), then the car settled on Gran Turismo 3's block where it stands (wheel loads, ride pitch, the engine's standing start and tire start) |
| Phases 1 .. 9 (prep, input, steering, slip ratios, aids, dynamics, brake heat) | The engine's (`ex::prep` .. `ex::clear_feedback`). A computer driver's throttle and brake go in as an analog pad's, its steering command as it gives it |
| Collision step | Gran Turismo 4's (`collide.*`: its walls and bodies) |
| Proximity, slipstream | The engine's (`ex::proximity`) |
| Phase 12 (suspension, attitude, feel, effects) | The engine's, the ground contact on Gran Turismo 4's road: each wheel's 24-row surface folded to the engine's 16 rows (`core_surface`), the engine's bumps on that row |
| Tire wear, pit flags, flaps | The engine's (`ex::tire_wear`, `ex::wear_flags`, `ex::flaps`); a pit stop's tire change fits new tires (`ex::tyres_start` on the changed wheels) |
| Distance along the course, laps, publish | Gran Turismo 4's |

## Cars it refuses

A car whose clutch the car works itself (`rules::clutch_pedal_works` false): the gearboxes without
steps (kinds 1 and 2), a hybrid's one-speed box (3), the kind 4 box (the MTR GMV), layout 7's motors
(the Acura DN-X) and an electric car. Gran Turismo 3's rules have none of them; the session throws
`std::runtime_error`.

## First sweep (2026-12-18)

`gt4tool drive <disc> <car> tsukuba 60 careful [--gt3]` on the US disc (SCUS-97328 v1.01): the line driver (tuned to Gran
Turismo 4's grip), from a standing start, 60 s. Every car drives under both; the order of the cars stays, Gran Turismo 3's
step 2 .. 8 % less distance in the minute. The Prius and the DN-X are refused under Gt3.

| Car | GT4: 400 m s | top km/h | m in 60 s | GT3: 400 m s | top km/h | m in 60 s |
|---|---|---|---|---|---|---|
| nsx_r_02 | 17.87 | 151.9 | 1510 | 17.98 | 138.3 | 1399 |
| rx7_spiritr_a_02 | 18.08 | 144.6 | 1488 | 18.48 | 133.5 | 1413 |
| impreza_wrx_sti_c_04 | 17.20 | 156.2 | 1537 | 17.55 | 134.0 | 1443 |
| mini_cooper_s_02 | 20.55 | 126.0 | 1268 | 20.32 | 120.8 | 1267 |
| civic_r_04 | 20.30 | 129.7 | 1307 | 20.32 | 123.0 | 1273 |
| golf_gti_05 | 20.08 | 128.1 | 1292 | 20.03 | 120.7 | 1273 |
| beetle_rsi_00 | 19.60 | 125.8 | 1320 | 19.28 | 120.7 | 1310 |
| corvette_z06_00 | 17.65 | 157.8 | 1532 | 18.00 | 143.4 | 1439 |
| ford_gt_05 | 15.83 | 212.1 | 1802 | 16.32 | 202.9 | 1656 |
| elise_111r_04 | 18.43 | 136.7 | 1429 | 18.05 | 129.6 | 1381 |
| _787b_91 | 14.55 | 256.4 | 1933 | 15.05 | 248.5 | 1875 |
| minolta_toyota_88cv_89 | 14.38 | 262.4 | 1938 | 14.88 | 252.9 | 1902 |
| r390_race_98 | 14.95 | 239.3 | 1879 | 15.67 | 231.5 | 1820 |
| impreza_wrc_03 | 16.70 | 178.9 | 1623 | 16.83 | 161.4 | 1549 |
| s2000_us_04 | 19.15 | 133.6 | 1359 | 18.85 | 126.9 | 1311 |
| cerbera_speed12_00 | 17.98 | 202.9 | 1589 | 18.20 | 193.4 | 1536 |

## Not done yet

- The Settings page's *Arcade physics* and *GT Mode physics* (screen_race.cpp `gt3_physics_asked`; licenses, missions and
  online races stay GT4); a race's record keeps its physics. Online lobbies and the scoreboard: later branches.
- The computer drivers are Gran Turismo 4's, tuned to its grip.
- The steering wheel's slip aid and the active steering are not run.
- `gt4tool drive <disc> <car> <course> [seconds] [straight | careful] --gt3` drives a car under it.
