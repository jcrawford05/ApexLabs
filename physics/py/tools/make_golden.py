"""Write the golden test vectors in ``physics/golden``.

The Python reference is the source of truth: this script records its outputs
for fixed inputs, and the C++ port must reproduce them (integration plan,
section 5.1). The Python regression test checks the checked-in files against
the current code, so after an intended model or data change, rerun this script
and state the change in the merge request.

    python tools/make_golden.py            (from physics/py)

All values are SI. Paths inside the files are relative to the repository root.
"""

import json
import math
import sys
from dataclasses import replace
from pathlib import Path

from apexphys import __version__, conditions, loads, powertrain, solver, straight_line, tire, units
from apexphys.atmosphere import air_density
from apexphys.mass import mass_properties
from apexphys.params import (
    default_environment,
    default_solver_config,
    load_car,
    load_physics_data,
    load_track,
)

REPO_ROOT = Path(__file__).resolve().parents[3]
GOLDEN_DIR = REPO_ROOT / "physics" / "golden"
CAR = "database/data/sample_vehicle.json"
TRACK = "database/data/sample_track.json"
# A track with a GPS outline, for the wind (the sample track has none).
OUTLINE_TRACK = "physics/py/tests/fixtures/openf1/monza_track.json"
COMPOUNDS = ("Soft Compound", "Medium Compound", "Hard Compound")

SPEEDS = (0.0, 5.0, 20.0, 40.0, 60.0, 80.0, 94.0)
CURVATURES = (0.0, 1.0 / 400.0, 1.0 / 180.0, 1.0 / 60.0, 1.0 / 25.0)


def _finite(value: float):
    """JSON has no infinity: an unlimited corner speed is stored as null."""
    return None if math.isinf(value) else value


def _header(env, fuel_kg: float, car_changes: dict | None = None) -> dict:
    header = {
        "schema_version": 1,
        "generator": f"apexphys {__version__}",
        "car": CAR,
        "fuel_kg": fuel_kg,
        "environment": {
            "air_temp_k": env.air_temp_k,
            "relative_humidity": env.relative_humidity,
            "sea_level_pressure_pa": env.sea_level_pressure_pa,
            "track_temp_k": env.track_temp_k,
            "wind_speed_m_s": env.wind_speed_m_s,
            "rain_frac": env.rain_frac,
            "grip_state": env.grip_state,
            "roughness_frac": env.roughness_frac,
            "track_evolution": env.track_evolution,
        },
    }
    if car_changes:
        header["car_changes"] = car_changes
    return header


def _function_cases(car, case) -> list[dict]:
    cases = []

    def add(function: str, args: dict, expected) -> None:
        cases.append({"function": function, "args": args, "expected": expected})

    for pressure_pa, temp_k, rh in (
        (101325.0, 288.15, 0.0),
        (101325.0, 297.15, 0.42),
        (90000.0, 308.15, 0.9),
    ):
        add(
            "air_density",
            {"pressure_pa": pressure_pa, "temp_k": temp_k, "relative_humidity": rh},
            air_density(pressure_pa, temp_k, rh),
        )

    for fuel_kg in (0.0, 30.0, 110.0):
        m = mass_properties(car, fuel_kg)
        add(
            "mass_properties",
            {"fuel_kg": fuel_kg},
            {
                "dry_parts_kg": m.dry_parts_kg,
                "min_mass_kg": m.min_mass_kg,
                "mandatory_ballast_kg": m.mandatory_ballast_kg,
                "overweight_kg": m.overweight_kg,
                "total_kg": m.total_kg,
                "x_cg_m": m.x_cg_m,
                "front_fraction": m.front_fraction,
            },
        )

    for omega in (0.0, 400.0, 733.0, 1100.0, 1333.3, 1570.0, 1600.0):
        add(
            "engine_torque",
            {"omega_rad_s": omega},
            powertrain.engine_torque(car.power_unit, omega),
        )
    add("peak_power", {}, powertrain.peak_power(car))

    for gear in range(1, powertrain.gear_count(car) + 1):
        add("gear_speed_limit", {"gear": gear}, powertrain.gear_speed_limit(car, gear))
        add(
            "effective_mass",
            {"mass_kg": case.mass.total_kg, "gear": gear},
            powertrain.effective_mass(car, case.mass.total_kg, gear),
        )
        for v in (10.0, 45.0, 90.0):
            add(
                "gear_force",
                {"v_m_s": v, "gear": gear},
                powertrain.gear_force(car, v, gear),
            )

    for load_n in (1000.0, 2500.0, 4000.0, 6000.0, 9000.0):
        for pressure_pa in (case.ambient_pressure_pa + 140000.0, case.ambient_pressure_pa + 170000.0):
            add(
                "friction_coefficient",
                {"pressure_abs_pa": pressure_pa, "load_n": load_n},
                tire.friction_coefficient(car.tire, pressure_pa, load_n),
            )

    for v in SPEEDS:
        for a_x in (-40.0, 0.0, 15.0):
            args = {"v_m_s": v, "a_x_m_s2": a_x}
            front, rear = loads.axle_loads(case, v, a_x)
            add("axle_loads", args, {"front_n": front, "rear_n": rear})
            add("grip_capacity", args, loads.grip_capacity(case, v, a_x))

    for v in SPEEDS:
        args = {"v_m_s": v}
        add("select_gear", args, powertrain.select_gear(car, v))
        add("drive_force", args, powertrain.drive_force(car, v))
        add("force_envelope", args, powertrain.force_envelope(car, v))
        add("traction_limit", args, straight_line.traction_limit(case, v))
        add("resistance_force", args, straight_line.resistance_force(case, v))
        add("normal_load", args, solver.normal_load(case, v))

    for curvature in CURVATURES:
        add(
            "corner_speed_limit",
            {"curvature_per_m": curvature},
            _finite(solver.corner_speed_limit(case, curvature)),
        )
        for v in SPEEDS:
            args = {"v_m_s": v, "curvature_per_m": curvature}
            add("lateral_use", args, solver.lateral_use(case, v, curvature))
            brake = solver.brake_state(case, v, curvature)
            add(
                "brake_state",
                args,
                {
                    "force_n": brake.force_n,
                    "front_load_n": brake.front_load_n,
                    "rear_load_n": brake.rear_load_n,
                    "limiting_axle": brake.limiting_axle,
                    "ideal_bias_front": brake.ideal_bias_front,
                },
            )
            add("max_acceleration", args, solver.max_acceleration(case, v, curvature))
            add("max_deceleration", args, solver.max_deceleration(case, v, curvature))

    v_top, limit = straight_line.top_speed(case)
    add("top_speed", {}, {"v_m_s": v_top, "limit": limit})
    return cases


def _condition_cases(data, car, env) -> list[dict]:
    """The placeholder track-condition functions (conditions.py)."""
    cc = data.calibration.conditions
    cases = []

    def add(function: str, args: dict, expected) -> None:
        cases.append({"function": function, "args": args, "expected": expected})

    for name in COMPOUNDS:
        tire_ = data.tire_compounds[name]
        for rain in (0.0, 0.15, 0.30, 0.5, 0.75, 0.9, 1.0):
            add("wet_grip_factor", {"compound": name, "rain_frac": rain},
                conditions.wet_grip_factor(tire_, cc, rain))
        for temp_c in (10.0, 30.0, 38.0, 46.0, 70.0):
            for rain in (0.0, 0.5):
                e = replace(env, track_temp_k=units.c_to_k(temp_c), rain_frac=rain)
                add("track_temp_factor",
                    {"compound": name, "track_temp_k": e.track_temp_k, "rain_frac": rain},
                    conditions.track_temp_factor(tire_, cc, e))
    for state in ("Green", "Rubbered-in", "Dusty"):
        for rough in (0.0, 0.3, 1.0):
            e = replace(env, grip_state=state, roughness_frac=rough)
            add("surface_factor", {"grip_state": state, "roughness_frac": rough},
                conditions.surface_factor(cc, e))
            add("floor_factor", {"roughness_frac": rough}, conditions.floor_factor(cc, e))
    for evolving in (True, False):
        for lap in (0, 1, 3, 20):
            e = replace(env, track_evolution=evolving)
            add("grip_factor", {"track_evolution": evolving, "lap_index": lap},
                conditions.grip_factor(car, e, cc, lap))
    for cooling in ("Closed", "Standard", "Open"):
        c = replace(car, setup=replace(car.setup, brake_cooling=cooling))
        add("drag_factor", {"brake_cooling": cooling}, conditions.drag_factor(c, cc))
        add("brake_force_factor", {"brake_cooling": cooling}, conditions.brake_force_factor(c, cc))
    for heading in (0.0, 0.7, math.pi / 2, 2.5, -math.pi / 2):
        add("headwind_m_s", {"wind_speed_m_s": 5.0, "heading_rad": heading},
            conditions.headwind_m_s(replace(env, wind_speed_m_s=5.0), cc, heading))
    for laps in (0, 1, 10, 200):
        add("fuel_after_laps", {"start_fuel_kg": 30.0, "lap_length_m": 5000.0, "laps": laps},
            conditions.fuel_after_laps(30.0, cc, 5000.0, laps))
    for a_x, a_y in ((0.0, 0.0), (-40.0, 10.0), (5.0, 35.0)):
        for rain in (0.0, 0.6):
            add("tire_temperature_k", {"a_x_m_s2": a_x, "a_y_m_s2": a_y, "rain_frac": rain},
                conditions.tire_temperature_k(car.tire, replace(env, rain_frac=rain), cc, a_x, a_y))
    return cases


def _lap_fields(lap) -> dict:
    return {
        "lap_time_s": lap.lap_time_s,
        "fuel_kg": lap.fuel_kg,
        "grip_factor": lap.grip_factor,
        "sector_times_s": list(lap.sector_times_s),
        "segment_times_s": list(lap.segment_times_s),
        "segment_min_speed_m_s": list(lap.segment_min_speed_m_s),
        "segment_peak_brake_m_s2": list(lap.segment_peak_brake_m_s2),
        "top_speed_m_s": lap.top_speed_m_s,
        "top_speed_at_m": lap.top_speed_at_m,
        "speed_m_s": list(lap.speed_m_s),
        "gear": list(lap.gear),
        "throttle": list(lap.throttle),
        "brake": list(lap.brake),
        "tire_temp_k": list(lap.tire_temp_k),
    }


def _run(car, track, track_path, env, cal, config, car_changes) -> dict:
    """A multi-lap run in changed conditions."""
    run = solver.solve_run(car, track, env, cal, config)
    return {
        **_header(env, config.start_fuel_kg, car_changes),
        "track": track_path,
        "ds_m": config.ds_m,
        "laps": config.laps,
        "standing_start": config.standing_start,
        "total_time_s": run.total_time_s,
        "fastest_lap_index": run.fastest_lap_index,
        "lap_results": [_lap_fields(lap) for lap in run.laps],
    }


def _lap(car, track, env, cal, config, track_path=TRACK) -> dict:
    lap = solver.solve_lap(car, track, env, cal, config)
    return {
        **_header(env, config.start_fuel_kg),
        "track": track_path,
        "ds_m": config.ds_m,
        "standing_start": config.standing_start,
        **_lap_fields(lap),
    }


def build_golden() -> dict[str, dict]:
    """File name -> document, for every golden file."""
    data = load_physics_data()
    car = load_car(REPO_ROOT / CAR, data)
    track = load_track(REPO_ROOT / TRACK)
    env = default_environment(data)
    cal = data.calibration
    config = default_solver_config()
    case = straight_line.make_case(car, env, cal, config.start_fuel_kg)

    # Every condition away from its default: wet-ish, cold, green, bumpy, soft
    # tires, closed brake ducts, three laps.
    wet_env = replace(
        env,
        rain_frac=0.4,
        track_temp_k=units.c_to_k(25.0),
        grip_state="Green",
        roughness_frac=0.6,
    )
    soft_closed = replace(
        car,
        tire=data.tire_compounds["Soft Compound"],
        setup=replace(car.setup, brake_cooling="Closed"),
    )
    changes = {"tire": "Soft Compound", "brake_cooling": "Closed"}
    outline = load_track(REPO_ROOT / OUTLINE_TRACK)
    windy = replace(env, wind_speed_m_s=units.kmh_to_ms(25.0))
    return {
        "functions.json": {
            **_header(env, config.start_fuel_kg),
            "cases": _function_cases(car, case),
        },
        "conditions.json": {
            **_header(env, config.start_fuel_kg),
            "cases": _condition_cases(data, car, env),
        },
        "demo_circuit_flying.json": _lap(car, track, env, cal, config),
        "demo_circuit_standing.json": _lap(
            car, track, env, cal, replace(config, standing_start=True)
        ),
        "demo_circuit_conditions_run.json": _run(
            soft_closed, track, TRACK, wet_env, cal, replace(config, laps=3), changes
        ),
        "monza_outline_wind.json": _lap(
            car, outline, windy, cal, replace(config, ds_m=5.0), OUTLINE_TRACK
        ),
    }


def to_text(doc: dict) -> str:
    """One top-level key per line, and one test case per line."""
    lines = []
    for key, value in doc.items():
        if isinstance(value, list) and value and isinstance(value[0], dict):
            body = ",\n".join("    " + json.dumps(item) for item in value)
            lines.append(f"  {json.dumps(key)}: [\n{body}\n  ]")
        else:
            lines.append(f"  {json.dumps(key)}: {json.dumps(value)}")
    return "{\n" + ",\n".join(lines) + "\n}\n"


def main() -> int:
    GOLDEN_DIR.mkdir(parents=True, exist_ok=True)
    for name, doc in build_golden().items():
        (GOLDEN_DIR / name).write_text(to_text(doc), encoding="utf-8", newline="\n")
        print(f"wrote {GOLDEN_DIR / name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
