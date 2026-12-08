# apexphys: Python reference for the physics model

The executable form of the Physics Model pages, built first and then ported to
C++ (see `Physics Model Resources/Physics-Model-Integration-Plan.md`). It is
never shipped with the desktop app.

## Setup (Python 3.11 or newer)

Run from `physics/py`:

```
py -3.12 -m venv .venv
.venv\Scripts\python -m pip install -e ".[dev]"
```

## Use

```
.venv\Scripts\python -m pytest
.venv\Scripts\python -m apexphys run --car ..\..\database\data\sample_vehicle.json --track ..\..\database\data\sample_track.json
.venv\Scripts\python -m apexphys straight-line --car ..\..\database\data\sample_vehicle.json --plots plots
```

`run` solves one lap (or `--laps N` laps) and prints the lap, sector and segment times (`--ds`,
`--fuel-kg`, `--standing-start`, `--laps N`, `--rain-pct P`; `--plots DIR` writes the speed trace).
`straight-line` prints mass, top speed and standing-start times, and with
`--plots` writes the tractive-force diagram and the acceleration run.

## What is in the package

| Module | Core part |
|---|---|
| `mass.py` | C1 mass, CG, weight distribution |
| `aero.py` | C2 element aero, ground effect, dynamic ride height, speed table |
| `loads.py` | C3 axle loads, load transfer, traction fixed point |
| `tire.py` | C4 load- and pressure-sensitive friction, friction ellipse |
| `powertrain.py`, `resistance.py` | C5 drive force, C6 drag and rolling resistance |
| `braking.py` | C7 brake bias, axle limits, balance |
| `solver.py`, `track.py` | C8 corner, forward and backward passes; outline curvature and slope |
| `readouts.py` | Setup screen readouts (mass, rake, drag area, floor load, braking, balance, top speed) |

Tests: `tests/unit` (closed-form checks per module), `tests/property`
(monotonicity, convergence, determinism), `tests/regression` (golden files) and
`tests/validation` (OpenF1 sanity bands, fixtures in `tests/fixtures/openf1`).

## Golden files

`physics/golden/*.json` holds this package's outputs for fixed inputs. The C++
port must reproduce them, and `tests/regression` fails when they no longer
match the code. After an intended model or data change, regenerate them and
state the change in the merge request:

```
.venv\Scripts\python tools\make_golden.py
```

Parameter files live in `physics/data/`. Car and track files use the app's
existing JSON formats (`database/data/sample_vehicle.json`, `sample_track.json`).
