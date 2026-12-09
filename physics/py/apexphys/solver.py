"""C8. Cornering limit and the three-pass quasi-steady-state lap solver.

The car is a point mass on the friction ellipse (C4) with aero (C2), the
powertrain (C5) and rolling resistance (C6). Axle load transfer and brake bias
Traction, braking and the cornering limit use the axle loads of C3, the load
sensitive tire of C4 and the brake bias of C7.

One call of ``solve_lap`` solves one lap at a fixed fuel load. ``solve_run``
solves ``SolverConfig.laps`` laps one after another, with the fuel burned, the
tire wear and the track evolution of conditions.py between them (placeholder
values; the thermal and wear models of Second Tier replace them).

In a wind each step has its own headwind, so the passes take one case per
step; they share one aero table.
"""

import math
from dataclasses import dataclass, replace

from apexphys import aero, braking, conditions, loads, powertrain, tire
from apexphys.straight_line import (
    StraightLineCase,
    make_case,
    resistance_force,
    slope_force,
    traction_limit,
)
from apexphys.track import TrackGrid, discretise
from apexphys.types import (
    Calibration,
    CarParams,
    Environment,
    LapSolution,
    RunSolution,
    SolverConfig,
    TrackModel,
)
from apexphys.units import G

BISECTION_STEPS = 60
MAX_PASSES = 50
CONVERGED_M_S = 1e-9


# ------------------------------------------------------------- grip limits


def normal_load(case: StraightLineCase, v: float) -> float:
    """Total tire load: weight plus downforce."""
    return case.mass.total_kg * G + aero.downforce(case.aero_table, case.air_speed(v))


def corner_speed_limit(case: StraightLineCase, curvature: float) -> float:
    """Highest speed the grip allows at ``curvature`` (1/m).

    Returns infinity on a straight, and in a corner where downforce grows
    faster than the grip needed, so the corner is not grip limited.
    """
    if curvature <= 0.0:
        return math.inf
    m = case.mass.total_kg

    def excess(v: float) -> float:
        """Cornering force demanded minus the grip available at speed v."""
        return m * v * v * curvature - loads.grip_capacity(case, v)

    v_high = max(0.0, case.aero_table.v_max_m_s - case.headwind_m_s)
    if excess(v_high) <= 0.0:
        return math.inf
    # Downforce depends on speed (ride height drops), so there is no closed
    # form; the excess is negative at rest and positive at v_high, so bisect.
    v_low = 0.0
    for _ in range(BISECTION_STEPS):
        v_mid = 0.5 * (v_low + v_high)
        if excess(v_mid) > 0.0:
            v_high = v_mid
        else:
            v_low = v_mid
    return 0.5 * (v_low + v_high)


def lateral_use(case: StraightLineCase, v: float, curvature: float) -> float:
    """Cornering force as a fraction of the lateral grip limit, 0..1."""
    if curvature <= 0.0:
        return 0.0
    demand = case.mass.total_kg * v * v * curvature
    return min(1.0, demand / loads.grip_capacity(case, v))


def max_acceleration(
    case: StraightLineCase, v: float, curvature: float, grade: float = 0.0
) -> float:
    """Largest forward acceleration at ``v`` on a slope ``grade`` (rise over run).

    Negative when resistance and the climb exceed the drive.
    """
    grip_left = tire.longitudinal_fraction(lateral_use(case, v, curvature))
    drive = min(powertrain.drive_force(case.car, v), traction_limit(case, v, grip_left, grade))
    gear = powertrain.select_gear(case.car, v)
    return (drive - resistance_force(case, v) - slope_force(case, grade)) / powertrain.effective_mass(
        case.car, case.mass.total_kg, gear
    )


def brake_state(
    case: StraightLineCase,
    v: float,
    curvature: float,
    bias_front: float | None = None,
    grade: float = 0.0,
) -> braking.BrakeState:
    """Braking limit at ``v`` with the grip the cornering leaves (C7).

    Drag, rolling resistance and an uphill slope all help the car slow down, so
    they set the deceleration the load transfer follows.
    """
    grip_left = tire.longitudinal_fraction(lateral_use(case, v, curvature))
    retarding = resistance_force(case, v) + slope_force(case, grade)
    return braking.brake_state(case, v, retarding, grip_left, bias_front)


def max_brake_force(
    case: StraightLineCase, v: float, curvature: float, grade: float = 0.0
) -> float:
    """Largest braking force the tires transmit, drag, rolling resistance and slope excluded."""
    return brake_state(case, v, curvature, grade=grade).force_n


def max_deceleration(
    case: StraightLineCase, v: float, curvature: float, grade: float = 0.0
) -> float:
    """Largest deceleration at ``v``, as a positive number (more uphill, less downhill)."""
    # Plain mass, not effective mass: see the braking module.
    return (
        max_brake_force(case, v, curvature, grade)
        + resistance_force(case, v)
        + slope_force(case, grade)
    ) / case.mass.total_kg


# ------------------------------------------------------------ speed profile


def _flying_profile(cases: list[StraightLineCase], grid: TrackGrid) -> list[float]:
    """Node speeds for a flying lap: corner pass, forward pass, backward pass.

    ``cases[i]`` is the car on step i (node i takes the case of the step it starts).
    """
    n, ds = grid.n_steps, grid.ds_m
    kappa = grid.step_curvature
    car = cases[0].car
    v_rev_limit = powertrain.gear_speed_limit(car, powertrain.gear_count(car))

    # 1. Corner pass.
    limit = [
        min(v_rev_limit, corner_speed_limit(cases[i], grid.node_curvature(i)))
        for i in range(n)
    ]
    # The lap is periodic, so start where the car is slowest and go round
    # until the speed back at that node stops changing.
    start = min(range(n), key=limit.__getitem__)
    v = list(limit)

    # 2. Forward pass: accelerate as hard as possible, capped by the corner pass.
    for _ in range(MAX_PASSES):
        before = v[start]
        for k in range(n):
            i = (start + k) % n
            j = (i + 1) % n
            v2 = v[i] * v[i] + 2.0 * max_acceleration(cases[i], v[i], kappa[i], grid.grade(i)) * ds
            v[j] = min(limit[j], math.sqrt(max(0.0, v2)))
        if abs(v[start] - before) <= CONVERGED_M_S:
            break

    # 3. Backward pass: brake as late as possible, capped by the forward pass.
    forward = list(v)
    for _ in range(MAX_PASSES):
        before = v[start]
        for k in range(n):
            j = (start - k) % n
            i = (j - 1) % n
            v2 = v[j] * v[j] + 2.0 * max_deceleration(cases[i], v[j], kappa[i], grid.grade(i)) * ds
            v[i] = min(forward[i], math.sqrt(v2))
        if abs(v[start] - before) <= CONVERGED_M_S:
            break
    return v


def _standing_profile(
    cases: list[StraightLineCase], grid: TrackGrid, flying: list[float]
) -> list[float]:
    """Node speeds from rest at the start line, never above the flying lap."""
    n, ds = grid.n_steps, grid.ds_m
    v = [0.0]
    for i in range(n):
        v2 = v[i] * v[i] + 2.0 * max_acceleration(cases[i], v[i], grid.step_curvature[i], grid.grade(i)) * ds
        v.append(min(flying[(i + 1) % n], math.sqrt(max(0.0, v2))))
    return v


# ----------------------------------------------------------------- solution


def _build_solution(
    cases: list[StraightLineCase],
    track: TrackModel,
    grid: TrackGrid,
    v: list[float],
    standing_start: bool,
    env: Environment,
    fuel_kg: float,
) -> LapSolution:
    car, m = cases[0].car, cases[0].mass.total_kg
    cc = cases[0].cal.conditions
    n, ds = grid.n_steps, grid.ds_m
    idle_omega = car.power_unit.torque_curve[0][0]

    time = [0.0]
    a_x, a_y, gears, omega, throttle, brake, tire_temp = [], [], [], [], [], [], []
    drive_n, brake_n, resist_n, downforce_n = [], [], [], []
    for i in range(n):
        case = cases[i]
        v0, v1, kappa = v[i], v[i + 1], grid.step_curvature[i]
        slope = slope_force(case, grid.grade(i))
        a = (v1 * v1 - v0 * v0) / (2.0 * ds)
        time.append(time[-1] + 2.0 * ds / (v0 + v1))
        gear = powertrain.select_gear(car, v0)

        # Tire force needed for this step. The forward pass evaluates forces
        # at the step's first node and the backward pass at its second, so
        # the channels use the same points.
        resist = resistance_force(case, v0)
        force = powertrain.effective_mass(car, m, gear) * a + resist + slope
        if force >= 0.0:
            available = powertrain.drive_force(car, v0)
            drive_n.append(force)
            brake_n.append(0.0)
            throttle.append(min(1.0, force / available) if available > 0.0 else 0.0)
            brake.append(0.0)
        else:
            resist = resistance_force(case, v1)
            gear_1 = powertrain.select_gear(car, v1)
            force = max(0.0, -(powertrain.effective_mass(car, m, gear_1) * a + resist + slope))
            available = max_brake_force(case, v1, kappa, grid.grade(i))
            drive_n.append(0.0)
            brake_n.append(force)
            throttle.append(0.0)
            brake.append(min(1.0, force / available) if available > 0.0 else 1.0)

        a_x.append(a)
        a_y.append(v0 * v0 * kappa)
        gears.append(gear)
        omega.append(max(idle_omega, powertrain.engine_speed(car, v0, gear)))
        resist_n.append(resist)
        downforce_n.append(aero.downforce(case.aero_table, case.air_speed(v0)))
        tire_temp.append(conditions.tire_temperature_k(car.tire, env, cc, a, a_y[-1]))

    segment_count = len(track.segments)
    segment_times = [0.0] * segment_count
    segment_min_speed = [math.inf] * segment_count
    segment_peak_brake = [0.0] * segment_count
    sector_times: dict[int, float] = {}
    for i in range(n):
        seg, dt = grid.step_segment[i], time[i + 1] - time[i]
        segment_times[seg] += dt
        segment_min_speed[seg] = min(segment_min_speed[seg], v[i], v[i + 1])
        if brake_n[i] > 0.0:
            segment_peak_brake[seg] = max(segment_peak_brake[seg], -a_x[i])
        sector_times[grid.step_sector[i]] = sector_times.get(grid.step_sector[i], 0.0) + dt

    top_node = max(range(n + 1), key=v.__getitem__)
    return LapSolution(
        ds_m=ds,
        standing_start=standing_start,
        distance_m=tuple(i * ds for i in range(n + 1)),
        speed_m_s=tuple(v),
        time_s=tuple(time),
        a_x_m_s2=tuple(a_x),
        a_y_m_s2=tuple(a_y),
        gear=tuple(gears),
        engine_omega_rad_s=tuple(omega),
        throttle=tuple(throttle),
        brake=tuple(brake),
        tire_temp_k=tuple(tire_temp),
        drive_force_n=tuple(drive_n),
        brake_force_n=tuple(brake_n),
        resistance_force_n=tuple(resist_n),
        downforce_n=tuple(downforce_n),
        segment=grid.step_segment,
        sector=grid.step_sector,
        lap_time_s=time[-1],
        sector_times_s=tuple(sector_times[s] for s in sorted(sector_times)),
        segment_times_s=tuple(segment_times),
        segment_min_speed_m_s=tuple(segment_min_speed),
        segment_peak_brake_m_s2=tuple(segment_peak_brake),
        top_speed_m_s=v[top_node],
        top_speed_at_m=top_node * ds,
        fuel_kg=fuel_kg,
        grip_factor=cases[0].grip_scale,
    )


def step_cases(
    case: StraightLineCase, grid: TrackGrid, env: Environment
) -> list[StraightLineCase]:
    """One case per step: the same car with each step's headwind (conditions.py).

    Without wind or without a track outline every step shares ``case``.
    """
    n = grid.n_steps
    if env.wind_speed_m_s == 0.0 or not grid.step_heading_rad:
        return [case] * n
    table = case.aero_table
    cc = case.cal.conditions
    return [
        replace(
            case,
            headwind_m_s=conditions.headwind_m_s(env, cc, heading),
            shared_aero_table=table,
        )
        for heading in grid.step_heading_rad
    ]


def _solve_on_grid(
    car: CarParams,
    track: TrackModel,
    grid: TrackGrid,
    env: Environment,
    cal: Calibration,
    fuel_kg: float,
    standing_start: bool,
    lap_index: int,
) -> LapSolution:
    case = make_case(car, env, cal, fuel_kg, lap_index)
    cases = step_cases(case, grid, env)
    flying = _flying_profile(cases, grid)
    if standing_start:
        nodes = _standing_profile(cases, grid, flying)
    else:
        nodes = flying + [flying[0]]
    return _build_solution(cases, track, grid, nodes, standing_start, env, fuel_kg)


def solve_lap(
    car: CarParams,
    track: TrackModel,
    env: Environment,
    cal: Calibration,
    config: SolverConfig,
) -> LapSolution:
    """Solve the first lap of a run (``config.laps`` is ignored).

    Deterministic: the same inputs always give the same output.
    """
    grid = discretise(track, config.ds_m)
    return _solve_on_grid(
        car, track, grid, env, cal, config.start_fuel_kg, config.standing_start, 0
    )


def solve_run(
    car: CarParams,
    track: TrackModel,
    env: Environment,
    cal: Calibration,
    config: SolverConfig,
) -> RunSolution:
    """Solve ``config.laps`` laps one after another (at least one).

    Lap k (from 0) carries the fuel left after k laps, k laps of tire wear and
    k laps of track evolution. Only lap 0 of a standing-start run starts from rest.
    """
    grid = discretise(track, config.ds_m)
    cc = cal.conditions
    laps = []
    for k in range(max(1, config.laps)):
        fuel = conditions.fuel_after_laps(config.start_fuel_kg, cc, grid.length_m, k)
        laps.append(
            _solve_on_grid(
                car, track, grid, env, cal, fuel, config.standing_start and k == 0, k
            )
        )
    return RunSolution(tuple(laps))


# ---------------------------------------------------------------- telemetry


@dataclass(frozen=True)
class Telemetry:
    """A lap resampled at a fixed spacing, for the Results screen and exports."""

    spacing_m: float
    distance_m: tuple[float, ...]
    speed_m_s: tuple[float, ...]
    throttle: tuple[float, ...]
    brake: tuple[float, ...]
    tire_temp_k: tuple[float, ...]  # placeholder (conditions.py)


def resample(solution: LapSolution, spacing_m: float) -> Telemetry:
    """Sample every ``spacing_m`` from the start line (4000 m at 5 m gives 800 points).

    Speed is interpolated between nodes; throttle, brake and tire temperature take the
    value of the step the sample lies in.
    """
    n = len(solution.a_x_m_s2)
    length = solution.ds_m * n
    count = max(1, round(length / spacing_m))
    distance, speed, throttle, brake, tire_temp = [], [], [], [], []
    for k in range(count):
        s = k * spacing_m
        step = min(n - 1, int(s / solution.ds_m))
        frac = s / solution.ds_m - step
        v0, v1 = solution.speed_m_s[step], solution.speed_m_s[step + 1]
        distance.append(s)
        speed.append(v0 + frac * (v1 - v0))
        throttle.append(solution.throttle[step])
        brake.append(solution.brake[step])
        tire_temp.append(solution.tire_temp_k[step])
    return Telemetry(
        spacing_m,
        tuple(distance),
        tuple(speed),
        tuple(throttle),
        tuple(brake),
        tuple(tire_temp),
    )
