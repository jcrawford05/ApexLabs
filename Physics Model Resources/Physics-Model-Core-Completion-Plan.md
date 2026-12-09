# Physics Model: Core Completion Plan

**Status:** Draft v0.4 · 2026-12-03 · tracks Physics Model v0.11 and Integration Plan v0.3 · plan only, no code changed

[← Overview](Physics-Model-Overview) · [Core Model](Physics-Model-Core) · [Integration Plan](Physics-Model-Integration-Plan)

This plan finishes the **Core model (C1 to C8)** in the Python reference (`physics/py/apexphys`) and tests it. It is phase P3 of the Integration Plan, broken into steps. Equations live on the Core page and are not repeated here.

## 1. Where we start

Built and tested (P0 to P2, 151 pytest tests per `physics/HANDOFF.md`):

| Module | State | File |
|---|---|---|
| C1 mass, CG, static loads | done | `mass.py` |
| C2 air density | done (sea-level pressure only) | `atmosphere.py` |
| C5 powertrain | done (placeholder torque curve and gears) | `powertrain.py` |
| C6 rolling resistance | done (no grade) | `resistance.py` |
| C8 corner limit, three-pass solver, standing start, telemetry | done, but on simplified C2, C3, C4, C7 | `solver.py`, `track.py`, `straight_line.py` |
| Readouts | partial | `readouts.py` |

Gaps this plan closes:

| Module | Gap | Where it shows |
|---|---|---|
| C2 aero | lumped `C_L·A` and `C_D·A` per package; wing angles, ride heights, floor have no effect | `aero.py`, `aero_packages.json` |
| C3 load transfer | missing; traction uses static rear load | `straight_line.traction_limit` |
| C4 tires | constant `μ`; no load sensitivity, no pressure factor | `tire.py` |
| C7 braking | no bias, no axle limits, no ideal bias; uses all four tires and effective mass | `solver.max_brake_force` |
| Readouts | no max decel, brake balance, floor load, stall margin | `readouts.py` |
| Floor slider leftovers | `floor_load_pct` default and `floor_setting` read | `params.py` lines 47 and 314, `types.py`, `sample_vehicle.json`, desktop UI |

## 2. Scope decisions this plan assumes

Items 1 to 4 were confirmed by J on 2026-12-03 (§6).

1. **Core means Python only.** There is no C++ port and no desktop work in this plan. The model is tested and retested in Python first; J will say when to start porting (§6, Q1).
   **Scope rule (J):** all work stays inside the `py` folder. Nothing in `desktop/` or `database/` is touched, and the shared `database/data/sample_vehicle.json` is left alone (§6, Q4, Q8).
2. **No floor slider.** Floor `C_L` comes from ride height, rake and the era's `floor_cl_scale`. Floor load (N and % at 250 km/h) and stall margin are reported values.
3. **Dynamic ride height comes in early.** The floor and stall margin are defined on `h_dyn`, and `h_dyn` needs the first-order compression `h_dyn = h_static − F_down,axle / k_axle` from T5. Only that formula comes into Core. The rest of T5 stays second tier (Q2).
4. **Temperature, wear, surface and wet factors stay at 1.0** inside `μ_eff` until T1, T2, T8. Only `g_pressure` and load sensitivity are new. `g_pressure` uses cold absolute pressure at sea level until T1 adds hot pressure (Q5).
5. **No lateral load transfer (T4).** Corner grip uses each axle's load split evenly left and right.
6. Values that cannot be derived (`C_L` per wing angle, `k_ls`, `p_opt`, `k_axle`, stall height) stay **[CAL] placeholders** with a note in each data file saying how they were chosen. Calibration against OpenF1 is Track D, not Core.

## 2a. Naming conventions (decision Q9)

Parameters in `physics/data/*.json` and the Python code use the conventions already in `database/schema.sql` and the sample car and tire files, so they can move into the database without renaming. The tables are not changed: values that have no column go in the existing JSON columns, the same way today's component properties do (`components.properties_json`, `cars.setup_json`).

| Convention | Examples in the database |
|---|---|
| `snake_case`, with the unit as the last word | `mass_kg`, `length_m`, `radius_m`, `front_ride_height_mm`, `front_wing_angle_deg`, `air_temp_c`, `top_speed_kmh`, `cost_usd`, `drag_area_m2`, `peak_power_kw`, `max_decel_g`, `wear_rate_per_km` |
| Percent values end in `_pct`; fractions have no unit word | `humidity_pct`, `throttle_pct`; `aero_balance_front` |
| Pressures in psi on the user side | `tire_pressure_front_psi`, `tire_pressure_rear_psi` (the engine converts to Pa and absolute internally) |
| Booleans start with `is_` | `is_template`, `is_available`, `is_read_only` |
| Ids end in `_id`; JSON columns end in `_json` | `regulation_id`, `properties_json`, `setup_json` |
| Component data is grouped by the existing types | Aero, Engine, Tire, Chassis, Brakes (`component_types`) |
| Course segments use `segment_type` (`straight`, `braking`, `corner`), `radius_m`, `direction` (`left`, `right`), `elevation_start_m`, `elevation_end_m` | `course_segments` |

Where today's physics names differ from the database's, rename them in step 1 (a mechanical change with no numeric effect):

| Today in `physics/` | Database name |
|---|---|
| `mu_ref` (tire) | `peak_grip_coeff` |
| `t_opt_c` (tire) | `optimal_temp_c` |
| `wear_rate_per_km` (tire) | same, no change |
| `balance_front` (aero) | `aero_balance_front` |
| `m_base_kg` (chassis) | `mass_kg`, the chassis component's mass in the database (540 kg); `driver_mass_kg` stays a separate line |
| `downforce_area_m2` (aero, positive) | The database stores `lift_area_m2` as a negative number (`-2.9`). Keep the database's name and sign in the data file and let the loader flip the sign internally, as it does today. |
| `max_rpm`, `mass_kg`, `drag_area_m2`, `wheelbase_m`, `cg_height_m` | already the same |

New parameters from steps 1 to 5 follow the same rules, for example `aero_front_wing_area_m2`, `aero_floor_cl_ref`, `aero_floor_stall_height_mm`, `tire_load_sensitivity_k`, `tire_pressure_optimal_psi`, `chassis_axle_ride_stiffness_n_per_m`. The era rule keys already used in `regulation_eras.json` (`min_mass_no_fuel`, `min_driver_mass`, `floor_cl_scale`) stay as the Core page names them. The `regulations` table has only a name, mass and budget limit today; the era rules stay in `regulation_eras.json` until the schema grows a rule table, which is outside this plan.

Parameters that exist only in the physics model (calibration constants such as `k_ls`, `p_opt`, `k_f`) are named the same way and kept in the data files; where they belong to a component, they go under that component's properties. Nothing here requires a database change.

## 3. Steps

Order follows dependencies, with the riskiest piece (the coupled solve in step 3) early. Each step ends with a green test run before the next starts. `make_golden.py` is rerun at each step that changes model output (2 to 5), after a reviewed before/after comparison of the reference lap (§4), so the regression test stays green throughout. Step 6 reviews the final result.

### Step 1. Data and parameter plumbing

- Rename the fields in §2a, with all tests passing unchanged and no numeric change (compare the golden files by value).
- Extend `aero_packages.json` and `types.AeroPackage` to per-element data, **each field added in the step that first uses it** (the `types.py` convention), so this list is built up across steps 2 to 4 and not all in step 1: front and rear wing area, aspect ratio, efficiency `e`, zero-lift angle, stall angle, `C_D,0`; floor `C_L,floor,ref`, `C_D,0,floor`, `k_f`, `h_stall`, rake response; `ξ` per element; ground-effect table `f(h/h_ref)`; `k_axle` per axle.
- Extend `tire_compounds.json` and `types.TireCompound`: `k_ls`, `F_z,ref`, `p_opt`, `k_p`.
- Remove `floor_load_pct` and `floor_setting` from `params.py` and `types.py`; make the loader ignore the key in old car files (warn once) so `sample_vehicle.json` still loads. Do not change the file itself: it is outside the `py` folder (§6, Q4).
- Keep a lumped, constant-coefficient package available as `aero.lumped_package` (used by tests of the other modules whose closed-form checks need a fixed `C_D·A`, `C_L·A` and front share).

**Done when:** loader tests cover the new fields, missing-field errors and the ignored legacy key; the existing 151 tests still pass.

**Status (2026-12-03):** the renames in §2a and the floor removal are done: `peak_grip_coeff`, `optimal_temp_k`, `aero_balance_front`, `mass_kg` (chassis), `lift_area_m2` in the data files, and `floor_load_pct` is ignored by the loader (`IGNORED_SETUP_KEYS`) with `floor_setting` removed from `CarSetup`. Two new loader tests were added. Golden files are unchanged and still pass. The new data fields are still to come with steps 2 to 4.

### Step 2. C2 aerodynamics

- Wing `C_L` from the finite-wing relation with the angle clamped at stall; induced drag; `C_D = C_D,0 + C_L²/(π e AR)`.
- Floor `C_L,floor = s_era · C_L,floor,ref · f(h_dyn, rake; h_stall)`; `C_D,floor = C_D,0 + k_f C_L²`; stall collapse below `h_stall`.
- Wing and floor ground-effect corrections via the `f` table (monotonic rise, then collapse).
- `C_D·A` summed over elements, including the duct term as a stub of 0 until T3. Per-element axle split with `ξ`.
- Fixed-point solve for `h_dyn` at each speed, since downforce lowers ride height which changes downforce. Precompute a lookup table over speed (one per car) so the solver does not iterate inside its inner loops.
- Report floor load at 250 km/h and the lap-minimum stall margin.

**Tests (new `tests/unit/test_aero.py`):**
- Finite-wing limits: `AR → ∞` gives `2π α`; `C_D,induced = 0` at `α = 0`; clamp at stall.
- `f` is monotonic then collapses at `h_stall`; the stall margin is negative exactly where `F_down,floor` drops.
- `s_era` scales floor `C_L` linearly; `floor_cl_scale = 0` gives zero floor downforce.
- Downforce is non-decreasing in speed up to stall; the fixed point converges in under 10 iterations and the lookup table matches direct solves within 0.1 %.
- Lumped-package regression: `aero.lumped_package` reproduces a given `C_L·A`, `C_D·A` and `ξ` exactly at every speed and ride height, so the old closed-form tests of the solver and straight-line model run on it unchanged.

**Status (2026-12-03): done.** `aero.py` (wings, floor, damped fixed-point ride height solve, speed table), element data in `aero_packages.json`, ride stiffness in `chassis.json`, readouts for floor load and stall margin, and the solver's corner limit is now a bisection because the downforce depends on speed. Golden files regenerated after review: Demo Circuit flying lap 65.078 s to 64.692 s, top speed unchanged at 340.0 km/h (rev limit), slow corners unchanged, fast corners 1 to 4 % faster and peak braking 4.8 to 5.2 g in the fast braking zone, all from downforce growing with speed through ground effect. The stock package totals `C_L·A` 2.90, `C_D·A` 1.10 and 42 % front at the static setup.

### Step 3. C3 load transfer and C4 tires (the coupled solve)

- C4: `μ(F_z) = μ_ref [1 − k_ls (F_z − F_z,ref)/F_z,ref]` per axle (per tire at half the axle load), times `g_pressure`. Friction ellipse stays; add separate `μ_x`, `μ_y` hooks, equal for now.
- C3: `F_z,f/r = static + downforce ∓ m a_x h / L`.
- Traction limit becomes `μ_x(F_z,r) F_z,r` with `F_z,r` depending on `a_x`, so solve `a_x` by fixed-point (3 to 6 iterations, as the Core page says for cornering).
- Corner limit iterates the same way because `μ` depends on load.

**Tests:**
- Conservation: `F_z,f + F_z,r = m g + F_down` for any `a_x` and speed.
- Sign: acceleration shifts load to the rear, braking to the front; zero `a_x` gives static plus downforce.
- `k_ls = 0` reproduces constant-`μ` results exactly (this keeps the Core page's closed-form checks valid).
- `k_ls > 0`: axle grip per unit load falls as load rises; corner speed is below the `k_ls = 0` case.
- Fixed-point convergence: iteration count bounded, result independent of the starting guess.
- `g_pressure` peaks at `p_opt`, is symmetric and never negative in the 20 to 26 psi range.
- Launch: standing-start 0 to 100 km/h time is shorter than P2 (rear load grows under acceleration), within a stated band.

**Status (2026-12-03): done, awaiting commit.** New `loads.py` (C3: axle loads, transfer, per-axle grip, grip capacity, and the traction fixed point); `tire.py` now has `friction_coefficient`, `load_factor` and `pressure_factor` (C4); `tire_compounds.json` gains `tire_load_sensitivity_k` (0.14, 0.15, 0.16), `tire_reference_load_n` (4000), `tire_pressure_optimal_psi` (21.5, 22.0, 22.5 gauge, stored absolute) and `tire_pressure_loss_per_psi2` (0.002), all placeholders. The cold gauge pressures on the setup are made absolute with the environment's ambient pressure (decision Q5). Traction limit and the corner limit use the coupled load solve; braking still uses the static split until step 4. Tests: 33 new or rewritten (`test_tire_loads.py`, traction and loader tests), closed-form solver tests run on `flat_grip` tires (`k_ls = 0`, no pressure loss). Golden files regenerated after review: flying lap 64.692 s to 63.758 s, standing lap 70.376 s to 68.774 s, top speed 340.0 km/h unchanged. Slow corners are 2 to 3 % faster rather than slower, because their per-tire load (about 2.3 to 2.9 kN) is below the 4 kN reference load, so the tire is on the high-grip side of the sensitivity curve; fast corners are slower (the 294 km/h corner drops to 285 km/h) and peak braking falls from 5.2 g to 4.8 g. `F_ref` is a placeholder; moving it toward the static wheel load would make slow corners match P2 and slow the fast ones further.

### Step 4. C7 braking

- Bias `β`, axle limits `μ F_z,f / β` and `μ F_z,r / (1−β)`, `F_b,max` as the minimum, loads from step 3 solved at the deceleration itself.
- `a_brake = (F_b,max + F_drag + F_rr) / m`. Use plain mass for grip-limited braking, not effective mass, and write the reason in the code and the Core page (HANDOFF flags this as a P3 item).
- `β_ideal = F_z,f / (F_z,f + F_z,r)` at maximum deceleration; balance readout with a tolerance band (front lock, balanced, rear lock).
- Friction ellipse applied per axle with the lateral demand (trail braking).
- Max deceleration at a reference speed becomes a readout (output, not input).

**Tests:**
- Without aero and with load transfer off: `a_brake = μ g` when `β = β_ideal`.
- `β > β_ideal` limits on the front axle, `β < β_ideal` on the rear; the limiting axle is reported.
- Braking power: more downforce gives higher deceleration at high speed; deceleration falls toward `μ g` as speed falls.
- Deceleration is monotonic in `β` on each side of the ideal and peaks at it.
- Lateral demand reduces braking by the ellipse factor.

**Status (2026-12-03): done, awaiting commit.** New `braking.py` (C7): `brake_state` solves the load transfer at the deceleration itself by fixed point and reports the largest force, the axle loads, the limiting axle and the ideal bias; `balance` classifies front lock, balanced or rear lock (band ±1.5 % bias). The solver's `max_brake_force` and `max_deceleration` use it, with plain mass in the deceleration (reason in the module docstring). The ellipse factor is the same on both axles. The balance and maximum-deceleration readouts are wired in step 6. Tests: 11 new in `test_braking.py`; the closed-form solver braking tests run with `no_transfer` (cg height 0, bias at the static split). Golden files regenerated after review: flying lap 63.758 s to 63.553 s, standing 68.774 s to 68.573 s, top speed unchanged. Peak braking rises 4.77 g to 5.02 g and the fast corner entry speed 269 to 277 km/h, because braking loads the front axle. The ideal bias is about 59.5 % front against the sample setup's 57 %, so the stock car is rear limited at most speeds (just outside the balanced band); that is the stock setup value, not changed.


### Step 5. C8 solver on the new models

- Corner pass uses the load-sensitive iteration; forward pass uses step 3 traction; backward pass uses step 4 braking.
- Keep the periodic start (slowest node) scheme and the convergence checks.
- Replace each simplified call in `solver.py` and `straight_line.py`; delete the old paths once tests pass.
- Cache per-car tables (aero lookup) so run time stays near P2's.

**Tests:**
- The Core page checks: terminal speed `F_drive = F_drag + F_rr`; no-aero corner `v = √(μ g R)` (with `k_ls = 0`); aero-dominant corner not grip limited; braking without aero; energy check over a lap; rake 0.75° with the updated wheelbase (recompute, since the wheelbase is now 3.40 m).
- Property tests (extend `tests/property`): lap time decreases with more downforce on a corner-heavy track until the drag penalty wins; lap time increases with mass; lap time converges as `ds` shrinks (1 m against 5 m, difference under a stated bound); speed never exceeds the corner limit, the rev limit or the braking envelope.
- Determinism: the same inputs give identical output twice.

**Status (2026-12-03): done, awaiting commit.** The step 3 and 4 code already runs inside the three-pass solver, and no simplified path is left. New: curvature now comes from the track's own GPS outline when the track file has one (`TrackModel.geometry_m`, read from `geometry.points`; `track.outline_curvature` smooths it with a 15 m Gaussian and takes heading change per step, so the signed total is exactly one turn). The segments still name the parts and give the sectors, and the Demo Circuit has no outline so it is unchanged (golden files untouched). This was J's call after the first band run: with fixed segment radii the model was 11 to 30 % slow and fast in the slowest corners; with the outline, lap time is 84.5 s against 79.3 s at Monza (+6.5 %), 74.7 s against 70.3 s at Monaco (+6.3 %) and 97.4 s against 85.8 s at Silverstone (+13.5 %). `STEP_5_LANDED` is now True. Top speed and peak braking pass on all three tracks, the Monaco slowest corner (51 against 46 km/h) and trace correlations at Monza (0.93) and Monaco (0.92) pass. Three comparisons still miss and are marked xfail with the reason in `KNOWN_GAPS` (`test_openf1_bands.py`): Monza slowest corner (97 against 73 km/h, the 15 m smoothing blunts the first chicane), Silverstone lap time and Silverstone trace correlation (0.897 against 0.9; the placeholder car has about half a 2024 car's downforce). Sensitivity to the smoothing width (5 to 20 m): a narrower width fixes Monza's slowest corner but slows every lap and adds noise, so 15 m stays until Track D calibrates. Property tests added: lap time converges as the step shrinks (1, 2 and 5 m within 0.05 % and 0.3 %). §5.4 is not fully met until those three pass or J accepts them as known gaps. Elevation is included: the outline's heights (0.1 m resolution, smoothed over 40 m) give a slope for every step (largest about 1.5 % at Monza, 9 % at Monaco), the weight component along the track enters the forward pass, the braking pass and the load transfer, and the slopes sum to zero round the lap. Not modelled: the normal-load change on crests and compressions, and the cosine of the slope on the weight (under 0.5 % at 10 %).

### Step 5b. OpenF1 sanity bands

A small, coarse check of solved laps for Monza, Silverstone and Monaco against the cached 2024 qualifying data (decision Q3). It catches gross errors, not tuning error.

- **Fixture:** copy the three `*_car_data.json`, `*_laps.json` and `*_session.json` files from `database/tools/openf1_cache/` into `physics/py/tests/fixtures/openf1/` (about 0.8 MB), so tests read only inside `physics/py`. Copy the three track files the same way if the tests need them there (Q8).
- **Test file:** `tests/validation/test_openf1_bands.py`. Each band has its own test, so a failure names the metric.
- **Statistics in the data** (computed from the cached files):

| Track | Fastest clean lap | Clean laps within 107 % | Lap-time spread (CV) | Speed-trap spread across drivers (CV) | Peak speed in sample | Slowest point in sample | Peak braking in sample (4 Hz) |
|---|---|---|---|---|---|---|---|
| Monza | 79.3 s | 87 | 1.0 % | 0.7 % | 347 km/h | 73 km/h | 5.7 g |
| Silverstone | 85.8 s | 80 | 1.9 % | 3.0 % | 325 km/h | 90 km/h | 5.7 g |
| Monaco | 70.3 s | 143 | 1.3 % | 0.8 % | 288 km/h | 46 km/h | 4.3 g |

The `car_data` files hold one driver and one lap, sampled about every 0.24 s, so braking peaks are smoothed and slightly low, and the slowest point can read a few km/h high.

- **Final bands.** Each is several times the observed driver-to-driver spread, because the model has placeholder numbers and a different era.

| Metric | Band | Basis |
|---|---|---|
| Top speed | model within ±8 % of the cached peak | 11 times the Monza speed-trap spread (0.7 %) and about 3 times the widest (Silverstone, 3.0 %) |
| Peak braking deceleration | 3.5 to 6.5 g | sampled peaks are 4.3 to 5.7 g and 4 Hz sampling under-reads them, so the upper bound leaves room above the data |
| Slowest-corner speed | model within ±12 % of the cached minimum | 4 Hz sampling errs by a few km/h, up to about 7 % at Monaco's 46 km/h, and grip and mass are uncalibrated |
| Lap time | model within ±10 % of the fastest clean lap | spread among clean laps is only 1 to 2 %, so 10 % only guards against gross errors |
| Speed-trace correlation | at least 0.9 | shape check, independent of scale |
| Braking point positions | within ±40 m (provisional) | cannot be checked from `car_data` alone; it needs Track D reference traces (D2), so this band stays disabled until then |

These tolerances stand in for D8 and do not tighten without calibration (Track D). A failing band is investigated before it is widened, and every widening is noted in the test file.

### Step 6. Readouts, golden files and reference lap

- `readouts.py` adds: max deceleration, brake balance, floor load (N and %), floor stall margin, drag tendency from `Σ C_D·A`.
- Regenerate `physics/golden/*` with `tools/make_golden.py`, **after** reviewing a before/after diff (§4). State the change in the commit message, as HANDOFF requires.
- Update `physics/py/README.md` and HANDOFF with the new state.

**Status (2026-12-03): done, awaiting commit.** `readouts.py` adds max deceleration at 250 km/h (3.55 g on a straight, flat road), the setup bias, the ideal bias (59.5 % front) and the balance word ("rear lock" for the stock 57 %); `cli straight-line` prints them. Floor load, stall margin and drag area were added in step 2. Golden files needed no further change in this step (readouts are not in them), and regenerating them gives identical files. `physics/py/README.md` now has the module table and test map, `HANDOFF.md` describes the new state, and the Core, Overview and Sources pages (repo and wiki) were updated: FIA Issue 21 in place of Issue 20, Car Mass measured without fuel, plain mass in braking, the solver's corner bisection, the outline curvature and slope, the rake check at 3.40 m (0.79 degrees), and the placeholder tire numbers.

## 4. Reference lap check

The Demo Circuit with the sample car gave a flying lap of **1:05.078** and a top speed of 340 km/h (rev limit) at the start of the plan. The result after each step, recorded from the golden files:

| Step | Flying lap | Standing lap | What moved it |
|---|---|---|---|
| Start (P2) | 65.078 s | not recorded | lumped aero, static loads, constant mu |
| 2. Aero | 64.692 s | 70.376 s | downforce grows with speed through ground effect |
| 3. Load transfer and tires | 63.758 s | 68.774 s | low-speed corners gain grip (tire load below the 4 kN reference), the 294 km/h corner loses (284.7), launch gains rear load |
| 4. Braking | 63.553 s | 68.573 s | braking loads the front axle: peak braking 4.77 g to 5.02 g, fast corner entry 269 to 277 km/h |

Final: **1:03.553** flying (2.3 % faster than P2), **1:08.573** standing, top speed unchanged at 340.0 km/h. Direction of each change against the expected table:

| Quantity | Expected | Result | Explained |
|---|---|---|---|
| Top speed | little or none | unchanged, 340.0 km/h | rev limit |
| Braking zones | shorter or longer, explained | peak 5.02 g (5.18 g in step 2, 4.77 g after step 3), shorter than after step 3 at speed | load transfer and bias (stock bias 57 % against ideal 59.5 %, rear limited) |
| Slow corners | slightly slower | 2 to 3 % faster | per-tire load 2.3 to 2.9 kN is below the 4 kN reference load, so the load-sensitive tire is on its high-grip side; `F_ref` is a placeholder |
| Fast corners | slightly slower or equal | slower (294 to 285 km/h, then 277 after braking changes entry) | load sensitivity at high load |
| Launch | faster | 70.376 s to 68.573 s standing lap | rear load under acceleration |
| Lap time | within about 3 % of 1:05.078 | 2.3 % faster | within the band |

The Demo Circuit has no outline, so its solved lap does not use the outline curvature or slope; the OpenF1 tracks do.

A change outside the table needs an explanation before the golden files are regenerated. This is a sanity check, not a validation against real data; the numbers are uncalibrated placeholders.

## 5. What "done" means for Core

Core is done when all of these hold:

1. C1 to C8 are implemented per the Core page, with the no-slider floor, and each Core formula is traceable to a function.
2. `pytest` is green, including every closed-form check on the Core page and the new unit, property and regression tests.
3. Golden files are regenerated after each reviewed output change and the regression test passes at the end.
4. The reference lap check (§4) is recorded and every difference is explained, and the OpenF1 sanity bands (step 5b) pass.
5. `floor_load_pct` and `floor_setting` are gone from `physics/py`; no path reads a floor slider.
6. Every placeholder value has a `note` in its data file saying it is uncalibrated.
7. Readouts exist for: car mass, front weight fraction, rake, drag area, peak power, top speed, max deceleration, brake balance, floor load, floor stall margin.
8. `physics/py/README.md` and `HANDOFF.md` describe the new state, and the Core and Overview pages match the code (era issue number, wheelbase, power).

Not required for Core: calibration against OpenF1 (Track D; only the coarse sanity bands in step 5b are in Core), tire temperature, wear, brake thermal, fuel burn, wind, multi-lap runs (P4), the C++ port and any desktop work (Track C).

## 6. Decisions

All answered by J on 2026-12-03:

| # | Decision | Answer |
|---|---|---|
| Q1 | C++ port part of this plan? | **No.** Python only. J will say when to port, after testing and retesting. |
| Q2 | First-order dynamic ride height (T5) in Core? | **Yes.** |
| Q3 | OpenF1 sanity bands in Core? | **Yes**, with the proposed tolerances. J left the final values to my judgement, backed by statistics from the cached data (§3, step 5b). |
| Q4 | Shared car file and desktop floor field | **Later.** All work stays inside the `py` folder. |
| Q5 | `g_pressure` on cold absolute pressure until T1 | **Yes.** |
| Q6 | "Car mass" without fuel, fuel shown separately | **Yes.** |
| Q7 | Marked placeholder values for uncalibrated numbers | **Yes.** |

| Q9 | Parameter names | **Follow the database's naming conventions** (§2a), because these values will be stored in the SQL database later. Read `database/schema.sql` and `database/data/*.json` for reference only; add nothing to the tables and change nothing in `database/`. |

| Q8 | Folder boundary | **`physics/` is the boundary.** Edits to `physics/py`, `physics/data`, `physics/golden`, `physics/HANDOFF.md` and the model pages are in scope; `desktop/` and `database/` are not touched. |

### 6.1 Note on OpenF1 sanity bands

J approved these (Q3). The cached OpenF1 data for Monaco, Monza and Silverstone is in `database/tools/openf1_cache/`. The sessions are 2024 qualifying, while the model is a 2026 car with a placeholder torque curve, gears and tire numbers, so the bands catch gross errors, not tuning accuracy. Calibration and held-out-circuit validation stay in Track D.

## 7. Risks

- **Coupled solves** (ride height, load transfer, load sensitivity) can fail to converge or slow the solver. Mitigation: lookup tables for aero, bounded fixed-point iterations with a test for convergence, and a timing check against the P2 run time.
- **Golden file churn.** Each model change regenerates the golden files, so every step's reference lap comparison (§4) is reviewed in that step; the C++ port starts only after step 6 so it does not chase moving golden files.
- **Placeholder drift.** A tuned placeholder can hide a bug. Keep closed-form tests independent of the placeholders (`k_ls = 0`, constant `μ`, no aero).
- **Shared files.** The car JSON and desktop headers are used by other work and are out of scope until J lifts the folder rule (Q4).

## Revision history

- v0.8: step 6 done; reference-lap table, readouts and docs. Definition of done (section 5): items 1 to 3, 5 to 8 met; item 4 (bands) met except three recorded gaps.
- v0.7: step 5 done; curvature and slope from the track outline (J), OpenF1 bands on with three recorded gaps.
- v0.6: step 4 done (braking, bias and load transfer).
- v0.5: step 3 done (load transfer and load-sensitive tires); status and the reference-lap change recorded.
- v0.4: J confirmed the `physics/` boundary (Q8) and asked for database naming conventions in the parameter files and code (Q9); added §2a.
- v0.3: J approved the OpenF1 sanity bands (Q3); added step 5b with bands set from statistics of the cached Monza, Silverstone and Monaco data.
- v0.2: recorded J's answers (no C++ port, dynamic ride height in Core, work limited to the py folder, placeholders accepted); added Q8 (folder boundary).
- v0.1: first draft of the Core completion plan.
