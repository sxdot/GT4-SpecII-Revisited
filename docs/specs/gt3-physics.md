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

## Not done yet

- The menus' option, replays' physics byte, online lobbies and the scoreboard (later branches).
- The computer drivers are Gran Turismo 4's, tuned to its grip.
- The steering wheel's slip aid and the active steering are not run.
- `gt4tool drive <disc> <car> <course> [seconds] [straight | careful] --gt3` drives a car under it.
