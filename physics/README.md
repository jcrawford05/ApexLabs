# apex_physics

The lap-time physics engine, in two matching implementations:

- `py/`: the Python reference model (`apexphys`). Model changes start here; see `py/README.md`.
- `include/`, `src/`: the C++17 port, built as the static library `apex_physics`
  for the desktop app. It must match the Python output in `golden/`.

| Path | What it is |
|---|---|
| `data/` | Parameter files (power units, tires, aero, chassis, brakes, eras, calibration). The app ships a copy. |
| `golden/` | Python outputs that the C++ must reproduce (written by `py/tools/make_golden.py`). |
| `include/apex/physics/` | Public headers. `solver.h` (`SolveLap`, `SolveRun`) and `params.h` (`LoadPhysicsData`, `MakeCar`, `LoadTrack`) are the entry points. |
| `src/` | The C++ sources. `src/io/params_json.cpp` is the only file that uses nlohmann_json. |
| `tests/golden_parity_test.cpp` | Checks every golden file (doctest). |
| `tools/apexsim.cpp` | Command-line runner, the C++ twin of `python -m apexphys run`. |

## Build and test

```
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
build\Release\apexsim --car ..\database\data\sample_vehicle.json --track ..\database\data\sample_track.json --laps 3 --rain-pct 40
```

CMake fetches nlohmann_json 3.11.3 and doctest 2.4.11. When the project is
included from another one with `add_subdirectory`, tests and `apexsim` are off
by default (`APEX_PHYSICS_BUILD_TESTS`).

## Using it from the app

`desktop/src/sim_bridge.h` maps the app's setup state to the engine and its
result back to a `RunResult`. The engine reads the `data/` folder at run time,
so the app has to ship it (planned location: `assets/physics`).

## Changing the model

1. Change the Python model and its tests.
2. Run `py/tools/make_golden.py` and review the changed golden files.
3. Make the same change in C++, keeping Python's operation order, until `ctest` passes.

Parity tolerances (integration plan §5.1): functions rel 1e-9, lap channels
rel 1e-6, lap times 1e-4 s.
