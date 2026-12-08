# Physics model: where we left off (2026-12-07)

Read `Physics Model Resources/Physics-Model-Integration-Plan.md` (v0.3) first. It
defines the phases named below. The model equations are in
`Physics-Model-Core.md` and `Physics-Model-Second-Tier.md`.

## State

- **Core model done in Python (plan `Physics-Model-Core-Completion-Plan.md`, steps 1 to 6).**
  C1 to C8 are implemented and tested: bottom-up mass and CG, element aero with
  dynamic ride height and a calculated floor load, load transfer, load-sensitive
  and pressure-sensitive tires, powertrain, resistances, braking with bias and
  load transfer at the deceleration, and the three-pass solver. 345 pytest tests
  pass here; 2 more (`test_cli.py`, which writes plots) need matplotlib and
  fail where it is not installed.
- **Track conditions, PLACEHOLDER model (2026-12-07, `apexphys/conditions.py`).**
  Every Weather, Surface and Simulation setting now changes the result, so the
  app's sliders all work before the Second Tier models exist. The effect sizes
  are rough estimates, not physics or data, and are marked [CAL] in
  `calibration.json` (`conditions` block) and `tire_compounds.json`:
  - Rain: grip factor per compound on a dry, damp and wet track (Soft
    1.00 / 0.88 / 0.74, Medium 1.00 / 0.85 / 0.70, Hard 1.00 / 0.80 / 0.64,
    slicks only). Rain 0 % is dry, 30 % damp, 75 % wet, blended in between;
    100 % adds a standing-water factor of 0.92.
  - Track temperature: `1 - 0.0002 (T - T_opt)^2`, at least 0.90, with T_opt
    30 / 38 / 46 C for Soft / Medium / Hard; water takes the effect away.
  - Surface: Green 0.96, Rubbered-in 1.00, Dusty 0.92; roughness costs up to
    5 % grip and 8 % floor downforce.
  - Brake cooling: drag x0.99 / 1.00 / 1.015 (Closed / Standard / Open);
    closed ducts also cut the usable braking force to 0.96 (fade).
  - Wind: from the north (no direction setting in the app), applied as a
    headwind along the outline's heading. Tracks without an outline get none.
  - Laps (`solve_run`): fuel burns 0.33 kg/km, grip falls 0.6 / 0.35 / 0.2 %
    per lap (wear) and track evolution adds 0.25 % per lap, at most 2 %.
    Evolution has no effect on a one-lap run.
  - A tire temperature channel for the Results chart (display only).
  The Core unit tests run with these effects off (the `cal` fixture in
  `tests/conftest.py`); `test_conditions.py` uses `full_cal`.
- **Track input.** A track file with a `geometry` outline (x, y, z every 10 m) gives
  the solver its curvature and slope; the segment list only names the parts and
  gives the sectors. The Demo Circuit has no outline and uses its corner radii.
- **OpenF1 sanity bands** (`tests/validation`) are on. Three comparisons still
  miss their band and are marked xfail with the reason in `KNOWN_GAPS`:
  Monza slowest corner (97 against 73 km/h), Silverstone lap time (97.3 s
  against 85.8 s) and Silverstone trace correlation (0.897 against 0.9). The
  causes are the placeholder car (about half a 2024 car's downforce) and the
  15 m outline smoothing; calibration is Track D.
- **Not started:** Track D (OpenF1 calibration), Track C (C++ port and desktop),
  the real second-tier modules (tire temperature and wear, brake thermal,
  wet running, wind) that replace the placeholders. There is no C++ under
  `physics/` yet.
- **Next:** the C++ port of the Core plus the conditions model, against
  `physics/golden`.

## Run it

From `physics/py` (the virtual environment is git-ignored; recreate it per `README.md`):

```
.venv\Scripts\python -m pytest
.venv\Scripts\python -m apexphys run --car ..\..\database\data\sample_vehicle.json --track ..\..\database\data\sample_track.json
.venv\Scripts\python tools\make_golden.py
```

Sample car on the Demo Circuit at the UI defaults: flying lap 1:03.992, standing-start lap 1:09.079, top speed 340 km/h (rev limit).
Before the conditions model it was 1:03.553; the difference is the default 30 % roughness.
The `run` command also takes `--laps N` and `--rain-pct P`.

## Decisions made

- D1: default era is "Apex 2026 Default". Its rules in
  `physics/data/regulation_eras.json` were read from FIA Section C Issue 21
  (2026-10-19), each with its article number.
- D2: `m_base` is 540 kg, with a separate 82 kg driver.
- D3: 723 kW peak power and a 3.40 m wheelbase.

## Things to know before changing the model

- **Placeholder data.** The torque curve, gear ratios, part positions,
  driveline efficiency, inertias and rolling resistance are uncalibrated. Each
  data file's `note` says which values are placeholders and how they were chosen.
- **Golden files gate changes.** `tests/regression` fails when the model or data
  no longer matches `physics/golden`. After an intended change, rerun
  `tools/make_golden.py` and say so in the commit.
- **Data names.** Parameters use the database's names (snake_case, unit as the last
  word: `peak_grip_coeff`, `optimal_temp_c`, `aero_balance_front`, `mass_kg`,
  `tire_load_sensitivity_k`, ...), because they will move into the SQL tables. The
  setup's `floor_load_pct` is ignored by the loader: floor load is a calculated
  readout, not a setting.
- **Braking uses plain mass.** `solver.max_deceleration` divides by the plain mass,
  not the effective mass (reason in `braking.py`).
- **Golden files** are regenerated at each step that changes output, after a
  before and after review of the reference lap (the plan's section 4 table).
  `conditions.json` covers the conditions functions, `demo_circuit_conditions_run.json`
  a three-lap run with every condition changed, and `monza_outline_wind.json` a
  lap in a wind on a track with an outline (the OpenF1 Monza test fixture).
- **Not modelled.** ERS-K speed taper and energy limits, shift time loss,
  banking, the load change over crests and compressions, intermediate and wet
  tires, hydroplaning. Rain, wind, wear, fuel burn and evolution exist only as
  the placeholders above.

## Open items for the team

- The stock car is 111 kg over the era minimum (881 kg against 770 kg).
- The UI power unit is 150 kg, below the 185 kg regulation minimum (plan gap 11).
- The Second-Tier page uses a fuel LHV of 43–44 MJ/kg; the 2026 limit is
  38–41 MJ/kg (plan gap 12).
- The Core, Overview and Sources pages still cite FIA Issue 20; the data uses Issue 21.
- Desktop defaults (`vehicle.h`, `sample_vehicle.json`) still say 3.60 m and 745 kW.
- Decisions D4 to D10 in the plan are still open.

## Working preferences

- The user makes all git commits. Do not commit; offer a commit message in the
  repo's "Added ..." style when asked.
