"""Command line.

``python -m apexphys run --car CAR.json --track TRACK.json``
``python -m apexphys straight-line --car CAR.json [--plots DIR]``
"""

import argparse
import sys
from dataclasses import replace
from pathlib import Path

from apexphys import __version__, units
from apexphys.params import (
    DEFAULT_DATA_DIR,
    ParamError,
    default_environment,
    default_solver_config,
    load_car,
    load_physics_data,
    load_track,
)
from apexphys.readouts import compute_readouts
from apexphys import conditions
from apexphys.solver import solve_run
from apexphys.straight_line import acceleration_run, make_case
from apexphys.types import CarParams, Environment, SolverConfig, TrackModel


def summarize(
    car: CarParams, track: TrackModel, env: Environment, config: SolverConfig
) -> str:
    """Plain-ASCII summary of the loaded inputs, in the units the UI shows."""
    setup = car.setup
    parts = [
        ("chassis", car.chassis.name, car.chassis.mass_kg),
        ("driver", "", car.chassis.driver_mass_kg),
        ("power unit", car.power_unit.name, car.power_unit.mass_kg),
        ("tires", car.tire.name, car.tire.mass_kg),
        ("brakes", car.brakes.name, car.brakes.mass_kg),
        ("aero", car.aero.name, car.aero.mass_kg),
        ("ballast", "", setup.ballast_kg),
    ]
    lines = [f"apexphys {__version__}", f"Car: {car.name} (era: {car.era.name})"]
    lines += [f"  {label:<11}{name:<24}{mass:7.1f} kg" for label, name, mass in parts]
    lines += [
        f"  dry parts: {sum(mass for _, _, mass in parts):.1f} kg (with driver, no fuel)",
        f"  wings {units.rad_to_deg(setup.front_wing_rad):.1f} / "
        f"{units.rad_to_deg(setup.rear_wing_rad):.1f} deg, "
        f"ride height {units.m_to_mm(setup.front_ride_height_m):.0f} / "
        f"{units.m_to_mm(setup.rear_ride_height_m):.0f} mm",
        f"  pressures {units.pa_to_psi(setup.pressure_front_pa):.1f} / "
        f"{units.pa_to_psi(setup.pressure_rear_pa):.1f} psi, "
        f"map {setup.power_map}, final drive {setup.final_drive:.2f}, "
        f"shift {units.rad_s_to_rpm(setup.shift_omega_rad_s):.0f} rpm",
        f"  brake bias {units.frac_to_pct(setup.brake_bias_front):.0f} % front, "
        f"cooling {setup.brake_cooling}",
        f"Track: {track.name}, {track.length_m:.0f} m, "
        f"{len(track.segments)} segments, {track.corner_count} corners, "
        f"{track.sector_count} sectors",
        f"Environment: {env.preset}, air {units.k_to_c(env.air_temp_k):.1f} C, "
        f"track {units.k_to_c(env.track_temp_k):.1f} C, "
        f"humidity {units.frac_to_pct(env.relative_humidity):.0f} %, "
        f"wind {units.ms_to_kmh(env.wind_speed_m_s):.1f} km/h, "
        f"rain {units.frac_to_pct(env.rain_frac):.0f} %, surface {env.grip_state}",
        f"Solver: ds {config.ds_m:g} m, {config.laps} lap(s), "
        f"{'standing' if config.standing_start else 'flying'} start, "
        f"{config.start_fuel_kg:g} kg fuel",
    ]
    return "\n".join(lines)


def _run(args: argparse.Namespace) -> int:
    data = load_physics_data(args.data)
    car = load_car(args.car, data)
    track = load_track(args.track)
    env = default_environment(data)
    config = default_solver_config()
    if args.ds is not None:
        if args.ds <= 0.0:
            raise ParamError("--ds must be positive")
        config = replace(config, ds_m=args.ds)
    if args.fuel_kg is not None:
        config = replace(config, start_fuel_kg=args.fuel_kg)
    if args.standing_start:
        config = replace(config, standing_start=True)
    if args.laps is not None:
        if args.laps < 1:
            raise ParamError("--laps must be at least 1")
        config = replace(config, laps=args.laps)
    if args.rain_pct is not None:
        if not 0.0 <= args.rain_pct <= 100.0:
            raise ParamError("--rain-pct must be between 0 and 100")
        env = replace(env, rain_frac=units.pct_to_frac(args.rain_pct))
    print(summarize(car, track, env, config))
    grip = conditions.grip_factor(car, env, data.calibration.conditions)
    print(f"Track-condition grip factor: x{grip:.3f} (placeholder model)")

    run = solve_run(car, track, env, data.calibration, config)
    if len(run.laps) > 1:
        for k, each in enumerate(run.laps, start=1):
            print(
                f"  lap {k:>2}: {format_lap_time(each.lap_time_s)}  "
                f"fuel {each.fuel_kg:5.1f} kg  grip x{each.grip_factor:.3f}"
            )
        print(f"Total: {format_lap_time(run.total_time_s)}, fastest lap {run.fastest_lap_index + 1}")
    lap = run.fastest_lap
    label = "Lap time" if len(run.laps) == 1 else "Fastest lap"
    print(f"{label}: {format_lap_time(lap.lap_time_s)}")
    print("Sectors: " + "  ".join(f"{t:.3f} s" for t in lap.sector_times_s))
    print(
        f"Top speed: {units.ms_to_kmh(lap.top_speed_m_s):.1f} km/h "
        f"at {lap.top_speed_at_m:.0f} m"
    )
    print(f"  {'#':>2} {'segment':<16}{'time s':>8}{'min km/h':>10}{'peak brake g':>14}")
    for seg, time_s, v_min, decel in zip(
        track.segments,
        lap.segment_times_s,
        lap.segment_min_speed_m_s,
        lap.segment_peak_brake_m_s2,
    ):
        print(
            f"  {seg.seq:>2} {seg.name:<16}{time_s:>8.3f}"
            f"{units.ms_to_kmh(v_min):>10.1f}{decel / units.G:>14.2f}"
        )

    if args.plots is not None:
        from apexphys import plots

        args.plots.mkdir(parents=True, exist_ok=True)
        plots.plot_speed_trace(car, track, lap, args.plots / "speed_trace.png")
        print(f"Plot written to {args.plots}")
    return 0


def format_lap_time(seconds: float) -> str:
    """1:05.078, the format the Results screen uses."""
    minutes, rest = divmod(seconds, 60.0)
    return f"{int(minutes)}:{rest:06.3f}"


def _straight_line(args: argparse.Namespace) -> int:
    data = load_physics_data(args.data)
    car = load_car(args.car, data)
    env = default_environment(data)
    fuel_kg = default_solver_config().start_fuel_kg if args.fuel_kg is None else args.fuel_kg
    cal = data.calibration

    r = compute_readouts(car, env, cal, fuel_kg)
    case = make_case(car, env, cal, fuel_kg)
    target = min(units.kmh_to_ms(300.0), 0.999 * r.top_speed_m_s)
    run = acceleration_run(case, target)

    print(f"apexphys {__version__}")
    print(f"Car: {car.name} (era: {car.era.name}), {fuel_kg:g} kg fuel")
    print(
        f"  mass {r.car_mass_kg:.1f} kg without fuel, {r.total_mass_kg:.1f} kg with fuel; "
        f"era minimum {r.min_mass_kg:.1f} kg"
    )
    print(
        f"  mandatory ballast {r.mandatory_ballast_kg:.1f} kg, "
        f"overweight {r.overweight_kg:.1f} kg"
    )
    print(
        f"  weight distribution {units.frac_to_pct(r.front_weight_fraction):.1f} % front, "
        f"rake {units.rad_to_deg(r.rake_rad):.2f} deg"
    )
    print(
        f"  drag area {r.drag_area_m2:.2f} m^2, "
        f"air density {r.air_density_kg_m3:.4f} kg/m^3"
    )
    print(
        f"  floor load {r.floor_load_n:.0f} N "
        f"({units.frac_to_pct(r.floor_load_fraction):.0f} % of downforce) at 250 km/h, "
        f"stall margin {units.m_to_mm(r.floor_stall_margin_m):.1f} mm at top speed"
    )
    print(
        f"  braking {r.max_deceleration_m_s2 / units.G:.2f} g at 250 km/h, "
        f"bias {units.frac_to_pct(r.brake_bias_front):.1f} % front "
        f"(ideal {units.frac_to_pct(r.ideal_brake_bias_front):.1f} %): {r.brake_balance}"
    )
    print(
        f"  peak power {units.w_to_kw(r.peak_power_w):.0f} kW ({car.setup.power_map} map), "
        f"top-gear limit {units.ms_to_kmh(r.top_gear_speed_m_s):.1f} km/h"
    )
    print(
        f"  top speed {units.ms_to_kmh(r.top_speed_m_s):.1f} km/h "
        f"(limited by {r.top_speed_limit})"
    )
    for kmh in (100.0, 200.0, 300.0):
        t = run.time_to(units.kmh_to_ms(kmh))
        result = "not reached" if t is None else f"{t:.2f} s"
        print(f"  0-{kmh:.0f} km/h: {result}")

    if args.plots is not None:
        from apexphys import plots

        args.plots.mkdir(parents=True, exist_ok=True)
        plots.plot_force_envelope(case, args.plots / "force_envelope.png")
        plots.plot_acceleration_run(case, run, args.plots / "acceleration_run.png")
        print(f"Plots written to {args.plots}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(prog="apexphys", description=__doc__)
    parser.add_argument("--version", action="version", version=__version__)
    commands = parser.add_subparsers(dest="command", required=True)

    run = commands.add_parser("run", help="solve a lap (or --laps laps) for a car on a track")
    run.add_argument("--car", type=Path, required=True, help="car JSON file")
    run.add_argument("--track", type=Path, required=True, help="track JSON file")
    run.add_argument("--ds", type=float, help="solver step in metres (default: 2)")
    run.add_argument("--fuel-kg", type=float, help="fuel on board (default: 30)")
    run.add_argument("--standing-start", action="store_true", help="start from rest")
    run.add_argument("--laps", type=int, help="laps to run (default: 1)")
    run.add_argument("--rain-pct", type=float, help="rain intensity 0..100 (default: 0)")
    run.add_argument("--plots", type=Path, help="directory to write the speed trace to")
    run.add_argument(
        "--data",
        type=Path,
        default=DEFAULT_DATA_DIR,
        help="parameter file directory (default: physics/data)",
    )
    run.set_defaults(handler=_run)

    straight = commands.add_parser(
        "straight-line", help="mass, top speed and standing-start acceleration"
    )
    straight.add_argument("--car", type=Path, required=True, help="car JSON file")
    straight.add_argument("--fuel-kg", type=float, help="fuel on board (default: 30)")
    straight.add_argument("--plots", type=Path, help="directory to write PNG plots to")
    straight.add_argument(
        "--data",
        type=Path,
        default=DEFAULT_DATA_DIR,
        help="parameter file directory (default: physics/data)",
    )
    straight.set_defaults(handler=_straight_line)

    args = parser.parse_args(argv)
    try:
        return args.handler(args)
    except ParamError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
