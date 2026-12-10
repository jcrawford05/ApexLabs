"""Placeholder track-condition model (conditions.py): rain, track temperature,
surface, wind, brake cooling, multi-lap fuel, wear and evolution.

The numbers are placeholders, so these tests check the shape of each effect
(where it is 1, which way it moves, that it is wired into the lap) and that the
values from the data files arrive, not that they are right.
"""

import json
import math
import shutil
from dataclasses import replace

import pytest

from apexphys import conditions, units
from apexphys.params import DEFAULT_DATA_DIR, ParamError, load_physics_data
from apexphys.solver import resample, solve_lap, solve_run
from apexphys.straight_line import make_case
from apexphys.track import discretise
from apexphys.types import ConditionsCalibration, TrackModel, TrackSegment
from conftest import SAMPLE_TRACK

COMPOUNDS = ("Soft Compound", "Medium Compound", "Hard Compound")


@pytest.fixture(scope="module")
def cc(full_cal):
    return full_cal.conditions


@pytest.fixture(scope="module")
def track():
    from apexphys.params import load_track

    return load_track(SAMPLE_TRACK)


@pytest.fixture(scope="module")
def config():
    from apexphys.params import default_solver_config

    return replace(default_solver_config(), ds_m=5.0)


@pytest.fixture(scope="module")
def base_time(car, track, env, full_cal, config):
    return solve_lap(car, track, env, full_cal, config).lap_time_s


def lap_time(car, track, env, cal, config):
    return solve_lap(car, track, env, cal, config).lap_time_s


# ------------------------------------------------------------- factor shapes


def test_wet_factors_come_from_the_compound_file(data, cc):
    expected = {
        "Soft Compound": (1.0, 0.88, 0.74),
        "Medium Compound": (1.0, 0.85, 0.70),
        "Hard Compound": (1.0, 0.80, 0.64),
    }
    for name, (dry, damp, wet) in expected.items():
        tire = data.tire_compounds[name]
        assert tire.wet_grip_factors == (dry, damp, wet)
        assert conditions.wet_grip_factor(tire, cc, 0.0) == pytest.approx(dry)
        assert conditions.wet_grip_factor(tire, cc, cc.damp_rain_frac) == pytest.approx(damp)
        assert conditions.wet_grip_factor(tire, cc, cc.wet_rain_frac) == pytest.approx(wet)


def test_wet_factor_blends_between_states_and_drops_in_standing_water(data, cc):
    tire = data.tire_compounds["Medium Compound"]
    halfway = 0.5 * (cc.damp_rain_frac + cc.wet_rain_frac)
    assert conditions.wet_grip_factor(tire, cc, halfway) == pytest.approx(0.5 * (0.85 + 0.70))
    assert conditions.wet_grip_factor(tire, cc, 1.0) == pytest.approx(0.70 * cc.standing_water_factor)
    factors = [conditions.wet_grip_factor(tire, cc, r / 20.0) for r in range(21)]
    assert all(b <= a for a, b in zip(factors, factors[1:]))


def test_softs_keep_the_most_grip_in_the_wet(data, cc):
    for rain in (cc.damp_rain_frac, cc.wet_rain_frac, 1.0):
        soft, medium, hard = (
            conditions.wet_grip_factor(data.tire_compounds[n], cc, rain) for n in COMPOUNDS
        )
        assert soft > medium > hard


def test_track_temperature_factor_peaks_at_the_optimum_and_has_a_floor(data, env, cc):
    tire = data.tire_compounds["Medium Compound"]
    at = lambda c: conditions.track_temp_factor(  # noqa: E731
        tire, cc, replace(env, track_temp_k=units.c_to_k(c), rain_frac=0.0)
    )
    assert at(38.0) == pytest.approx(1.0)
    assert at(28.0) == pytest.approx(at(48.0))
    assert at(28.0) == pytest.approx(1.0 - cc.track_temp_loss_per_k2 * 100.0)
    assert at(-40.0) == pytest.approx(cc.track_temp_min_factor)


def test_water_takes_away_the_track_temperature_effect(data, env, cc):
    tire = data.tire_compounds["Medium Compound"]
    cold = replace(env, track_temp_k=units.c_to_k(15.0))
    dry = conditions.track_temp_factor(tire, cc, replace(cold, rain_frac=0.0))
    damp = conditions.track_temp_factor(tire, cc, replace(cold, rain_frac=0.3))
    wet = conditions.track_temp_factor(tire, cc, replace(cold, rain_frac=cc.wet_rain_frac))
    assert dry < damp < wet == pytest.approx(1.0)


def test_surface_factor(env, cc):
    smooth = replace(env, roughness_frac=0.0)
    assert conditions.surface_factor(cc, replace(smooth, grip_state="Rubbered-in")) == 1.0
    assert conditions.surface_factor(cc, replace(smooth, grip_state="Green")) == pytest.approx(0.96)
    assert conditions.surface_factor(cc, replace(smooth, grip_state="Dusty")) == pytest.approx(0.92)
    rough = replace(env, grip_state="Rubbered-in", roughness_frac=1.0)
    assert conditions.surface_factor(cc, rough) == pytest.approx(1.0 - cc.roughness_grip_loss)
    assert conditions.floor_factor(cc, rough) == pytest.approx(1.0 - cc.roughness_floor_loss)


def test_evolution_needs_laps_and_is_capped(env, cc):
    assert conditions.evolution_factor(cc, env, 0) == 1.0
    assert conditions.evolution_factor(cc, env, 1) == pytest.approx(1.0 + cc.evolution_gain_per_lap)
    assert conditions.evolution_factor(cc, env, 1000) == pytest.approx(1.0 + cc.evolution_max_gain)
    assert conditions.evolution_factor(cc, replace(env, track_evolution=False), 5) == 1.0


def test_wear_costs_grip_per_lap_and_hards_wear_slowest(data):
    soft, medium, hard = (data.tire_compounds[n] for n in COMPOUNDS)
    assert conditions.wear_factor(medium, 0) == 1.0
    assert conditions.wear_factor(medium, 4) == pytest.approx(1.0 - 4 * medium.grip_loss_per_lap)
    assert conditions.wear_factor(soft, 10) < conditions.wear_factor(medium, 10) < conditions.wear_factor(hard, 10)


def test_neutral_calibration_changes_nothing(car, env):
    neutral = ConditionsCalibration()
    tire = replace(car.tire, wet_grip_factors=(1.0, 1.0, 1.0), grip_loss_per_lap=0.0)
    plain = replace(car, tire=tire)
    harsh = replace(
        env, rain_frac=1.0, track_temp_k=units.c_to_k(5.0), grip_state="Dusty", roughness_frac=1.0
    )
    assert conditions.grip_factor(plain, harsh, neutral, lap_index=7) == 1.0
    assert conditions.drag_factor(car, neutral) == 1.0
    assert conditions.brake_force_factor(car, neutral) == 1.0
    assert conditions.floor_factor(neutral, harsh) == 1.0


def test_headwind_follows_the_heading(env, cc):
    north_wind = replace(env, wind_speed_m_s=10.0)
    assert conditions.headwind_m_s(north_wind, cc, math.pi / 2) == pytest.approx(10.0)
    assert conditions.headwind_m_s(north_wind, cc, -math.pi / 2) == pytest.approx(-10.0)
    assert conditions.headwind_m_s(north_wind, cc, 0.0) == pytest.approx(0.0, abs=1e-12)
    east = replace(cc, wind_from_rad=math.pi / 2)
    assert conditions.headwind_m_s(north_wind, east, 0.0) == pytest.approx(10.0)


def test_fuel_never_goes_below_zero(cc):
    assert conditions.fuel_after_laps(30.0, cc, 5000.0, 1) == pytest.approx(
        30.0 - cc.fuel_burn_kg_per_m * 5000.0
    )
    assert conditions.fuel_after_laps(1.0, cc, 5000.0, 50) == 0.0


def test_case_carries_the_factors(car, env, full_cal):
    closed = replace(car, setup=replace(car.setup, brake_cooling="Closed"))
    case = make_case(closed, replace(env, rain_frac=0.75), full_cal, 30.0)
    cc = full_cal.conditions
    assert case.grip_scale == pytest.approx(conditions.grip_factor(closed, replace(env, rain_frac=0.75), cc))
    assert case.brake_force_scale == pytest.approx(0.96)
    assert case.drag_scale == pytest.approx(0.99)
    assert case.floor_scale == pytest.approx(conditions.floor_factor(cc, env))


# -------------------------------------------------------- effects on the lap


def test_rain_slows_the_lap_more_the_heavier_it_is(car, track, env, full_cal, config, base_time):
    times = [
        lap_time(car, track, replace(env, rain_frac=r), full_cal, config)
        for r in (0.15, 0.30, 0.75, 1.0)
    ]
    assert base_time < times[0] < times[1] < times[2] < times[3]


def test_softs_are_fastest_dry_and_lose_least_in_the_wet(data, car, track, env, full_cal, config):
    def times(rain):
        return [
            lap_time(replace(car, tire=data.tire_compounds[n]), track, replace(env, rain_frac=rain), full_cal, config)
            for n in COMPOUNDS
        ]

    dry, wet = times(0.0), times(0.75)
    assert dry[0] < dry[1] < dry[2]
    assert wet[0] < wet[1] < wet[2]
    assert wet[0] - dry[0] < wet[2] - dry[2]


def test_track_temperature_away_from_the_optimum_is_slower(car, track, env, full_cal, config):
    at = lambda c: lap_time(car, track, replace(env, track_temp_k=units.c_to_k(c)), full_cal, config)  # noqa: E731
    best = at(38.0)
    assert at(20.0) > best and at(56.0) > best


def test_surface_settings_change_the_lap(car, track, env, full_cal, config, base_time):
    assert lap_time(car, track, replace(env, grip_state="Green"), full_cal, config) > base_time
    assert lap_time(car, track, replace(env, grip_state="Dusty"), full_cal, config) > lap_time(
        car, track, replace(env, grip_state="Green"), full_cal, config
    )
    smooth = lap_time(car, track, replace(env, roughness_frac=0.0), full_cal, config)
    bumpy = lap_time(car, track, replace(env, roughness_frac=1.0), full_cal, config)
    assert smooth < base_time < bumpy


def test_brake_cooling_changes_the_lap(car, track, env, full_cal, config, base_time):
    for cooling in ("Closed", "Open"):
        cooled = replace(car, setup=replace(car.setup, brake_cooling=cooling))
        assert lap_time(cooled, track, env, full_cal, config) != pytest.approx(base_time, abs=1e-6)


# ------------------------------------------------------------------- wind


def stadium(radius_m=60.0, straight_m=500.0, step_m=10.0):
    """Two east-west straights joined by half circles, counter-clockwise."""
    pts = []
    n_straight = round(straight_m / step_m)
    n_arc = round(math.pi * radius_m / step_m)
    for i in range(n_straight):
        pts.append((i * step_m, -radius_m))
    cx = n_straight * step_m
    for i in range(n_arc):
        a = -math.pi / 2 + math.pi * i / n_arc
        pts.append((cx + radius_m * math.cos(a), radius_m * math.sin(a)))
    for i in range(n_straight):
        pts.append((cx - i * step_m, radius_m))
    for i in range(n_arc):
        a = math.pi / 2 + math.pi * i / n_arc
        pts.append((radius_m * math.cos(a), radius_m * math.sin(a)))
    length = 2.0 * straight_m + 2.0 * math.pi * radius_m
    seg = TrackSegment(1, "Lap", "straight", 1, length, 0.0)
    return TrackModel("Stadium", (seg,), geometry_m=tuple(pts))


def test_grid_headings_follow_the_outline():
    grid = discretise(stadium(), 5.0)
    assert len(grid.step_heading_rad) == grid.n_steps
    # The first straight runs east, the second west.
    assert math.cos(grid.step_heading_rad[40]) == pytest.approx(1.0, abs=1e-3)
    back = grid.n_steps // 2 + 40
    assert math.cos(grid.step_heading_rad[back]) == pytest.approx(-1.0, abs=1e-3)


def test_tracks_without_an_outline_have_no_headings(track):
    assert discretise(track, 5.0).step_heading_rad == ()


def test_wind_changes_the_lap_on_an_outline(car, env, full_cal, config):
    oval = stadium()
    calm = solve_lap(car, oval, replace(env, wind_speed_m_s=0.0), full_cal, config)
    east = replace(full_cal, conditions=replace(full_cal.conditions, wind_from_rad=math.pi / 2))
    windy = solve_lap(car, oval, replace(env, wind_speed_m_s=10.0), east, config)
    assert windy.lap_time_s != pytest.approx(calm.lap_time_s, abs=1e-6)
    # Into the wind on the first (eastbound) straight, so more drag and a lower
    # top speed there; with the wind on the way back, so a higher one. (Out of
    # a slow corner a headwind can help: more downforce, more traction.)
    def straight_top(lap, start_m, end_m):
        return max(v for s, v in zip(lap.distance_m, lap.speed_m_s) if start_m <= s <= end_m)

    first, back = (0.0, 500.0), (500.0 + 60.0 * math.pi, 1000.0 + 60.0 * math.pi)
    assert straight_top(windy, *first) < straight_top(calm, *first)
    assert straight_top(windy, *back) > straight_top(calm, *back)


def test_wind_has_no_effect_without_an_outline(car, track, env, full_cal, config):
    calm = lap_time(car, track, replace(env, wind_speed_m_s=0.0), full_cal, config)
    windy = lap_time(car, track, replace(env, wind_speed_m_s=20.0), full_cal, config)
    assert windy == calm


# --------------------------------------------------------------- multi-lap


def test_run_solves_every_lap_and_burns_fuel(car, track, env, full_cal, config):
    run = solve_run(car, track, env, full_cal, replace(config, laps=3))
    assert len(run.laps) == 3
    first = solve_lap(car, track, env, full_cal, config)
    assert run.laps[0].lap_time_s == first.lap_time_s
    burn = full_cal.conditions.fuel_burn_kg_per_m * track.length_m
    fuel = [lap.fuel_kg for lap in run.laps]
    assert fuel == pytest.approx([config.start_fuel_kg - k * burn for k in range(3)])
    assert run.total_time_s == pytest.approx(sum(lap.lap_time_s for lap in run.laps))
    assert run.fastest_lap is run.laps[run.fastest_lap_index]


def test_only_the_first_lap_starts_from_rest(car, track, env, full_cal, config):
    run = solve_run(car, track, env, full_cal, replace(config, laps=2, standing_start=True))
    assert run.laps[0].speed_m_s[0] == 0.0
    assert run.laps[1].speed_m_s[0] > 0.0


def test_track_evolution_matters_only_over_several_laps(car, track, env, full_cal, config):
    static_env = replace(env, track_evolution=False)
    assert lap_time(car, track, static_env, full_cal, config) == lap_time(
        car, track, env, full_cal, config
    )
    evolving = solve_run(car, track, env, full_cal, replace(config, laps=4))
    static = solve_run(car, track, static_env, full_cal, replace(config, laps=4))
    assert evolving.laps[3].lap_time_s < static.laps[3].lap_time_s
    assert evolving.laps[3].grip_factor > static.laps[3].grip_factor


def test_wear_lowers_the_grip_lap_by_lap(car, track, env, full_cal, config):
    run = solve_run(car, track, replace(env, track_evolution=False), full_cal, replace(config, laps=3))
    grip = [lap.grip_factor for lap in run.laps]
    assert grip[0] > grip[1] > grip[2]


def test_a_run_has_at_least_one_lap(car, track, env, full_cal, config):
    assert len(solve_run(car, track, env, full_cal, replace(config, laps=0)).laps) == 1


# ---------------------------------------------------- tire temperature


def test_tire_temperature_channel(car, track, env, full_cal, config):
    dry = solve_lap(car, track, env, full_cal, config)
    wet = solve_lap(car, track, replace(env, rain_frac=0.75), full_cal, config)
    assert len(dry.tire_temp_k) == len(dry.a_x_m_s2)
    assert max(dry.tire_temp_k) > min(dry.tire_temp_k)
    assert sum(wet.tire_temp_k) / len(wet.tire_temp_k) < sum(dry.tire_temp_k) / len(dry.tire_temp_k)
    telemetry = resample(dry, config.telemetry_spacing_m)
    assert len(telemetry.tire_temp_k) == len(telemetry.distance_m)


# ------------------------------------------------------------------ loading


def test_conditions_values_are_loaded(full_cal):
    cc = full_cal.conditions
    assert cc.damp_rain_frac == pytest.approx(0.30)
    assert cc.wet_rain_frac == pytest.approx(0.75)
    assert cc.grip_state_factors == (0.96, 1.0, 0.92)
    assert cc.brake_cooling_drag_factors == (0.99, 1.0, 1.015)
    assert cc.fuel_burn_kg_per_m == pytest.approx(0.33e-3)


def test_missing_conditions_block_is_named(tmp_path):
    shutil.copytree(DEFAULT_DATA_DIR, tmp_path / "data")
    path = tmp_path / "data" / "calibration.json"
    doc = json.loads(path.read_text(encoding="utf-8"))
    del doc["conditions"]
    path.write_text(json.dumps(doc), encoding="utf-8")
    with pytest.raises(ParamError, match="conditions"):
        load_physics_data(tmp_path / "data")


def test_rain_thresholds_must_be_in_order(tmp_path):
    shutil.copytree(DEFAULT_DATA_DIR, tmp_path / "data")
    path = tmp_path / "data" / "calibration.json"
    doc = json.loads(path.read_text(encoding="utf-8"))
    doc["conditions"]["rain"]["damp_rain_pct"] = 80.0
    path.write_text(json.dumps(doc), encoding="utf-8")
    with pytest.raises(ParamError, match="damp_rain_pct"):
        load_physics_data(tmp_path / "data")


def test_missing_compound_wet_factors_are_named(tmp_path):
    shutil.copytree(DEFAULT_DATA_DIR, tmp_path / "data")
    path = tmp_path / "data" / "tire_compounds.json"
    doc = json.loads(path.read_text(encoding="utf-8"))
    del doc["compounds"][0]["wet_grip_factors"]["damp"]
    path.write_text(json.dumps(doc), encoding="utf-8")
    with pytest.raises(ParamError, match="damp"):
        load_physics_data(tmp_path / "data")
