"""Straight-line performance: forces, top speed and the acceleration run.

This is the phase P1 end-to-end check of C1, C2, C5 and C6. The forces here
are the ones the C8 forward pass uses on a straight. The traction limit
includes the load the car's own acceleration moves onto the rear axle (C3)
and the load sensitivity of the tire (C4).
"""

import math
from dataclasses import dataclass
from functools import cached_property

from apexphys import aero, conditions, loads, powertrain, resistance
from apexphys.atmosphere import environment_air_density
from apexphys.mass import MassProperties, mass_properties
from apexphys.types import Calibration, CarParams, Environment
from apexphys.units import G


@dataclass(frozen=True)
class StraightLineCase:
    car: CarParams
    mass: MassProperties
    rho: float
    cal: Calibration
    ambient_pressure_pa: float  # tire pressures are cold gauge; C4 uses them absolute
    # Track-condition factors (conditions.py); 1 and 0 change nothing.
    grip_scale: float = 1.0  # on every tire's friction coefficient
    brake_force_scale: float = 1.0  # share of the tire-limited braking force the brakes use
    drag_scale: float = 1.0
    floor_scale: float = 1.0
    headwind_m_s: float = 0.0  # wind against the car's direction of travel
    # A table to reuse instead of building one (for copies that differ only in
    # the headwind, which does not change the coefficients).
    shared_aero_table: aero.AeroTable | None = None

    @cached_property
    def aero_table(self) -> aero.AeroTable:
        """Aero coefficients over air speed for this car and air density (C2)."""
        if self.shared_aero_table is not None:
            return self.shared_aero_table
        v_max = 1.1 * powertrain.gear_speed_limit(self.car, powertrain.gear_count(self.car))
        return aero.build_table(self.car, self.rho, v_max, self.drag_scale, self.floor_scale)

    def air_speed(self, v: float) -> float:
        """Speed of the air over the car at ground speed ``v``, never negative."""
        return max(0.0, v + self.headwind_m_s)


def make_case(
    car: CarParams, env: Environment, cal: Calibration, fuel_kg: float, lap_index: int = 0
) -> StraightLineCase:
    """The car at one fuel load, with the track conditions of lap ``lap_index``
    (0 = the first lap; later laps add tire wear and track evolution)."""
    cc = cal.conditions
    return StraightLineCase(
        car=car,
        mass=mass_properties(car, fuel_kg),
        rho=environment_air_density(env),
        cal=cal,
        ambient_pressure_pa=env.sea_level_pressure_pa,
        grip_scale=conditions.grip_factor(car, env, cc, lap_index),
        brake_force_scale=conditions.brake_force_factor(car, cc),
        drag_scale=conditions.drag_factor(car, cc),
        floor_scale=conditions.floor_factor(cc, env),
    )


def slope_force(case: StraightLineCase, grade: float) -> float:
    """Component of the weight along the track, positive uphill (rise over run ``grade``)."""
    return case.mass.total_kg * G * grade / math.sqrt(1.0 + grade * grade)


def traction_limit(
    case: StraightLineCase, v: float, grip_left: float = 1.0, grade: float = 0.0
) -> float:
    """Largest drive force the rear tires can transmit (rear-wheel drive).

    ``grip_left`` is the share of the grip the friction ellipse leaves after
    cornering. The rear load includes the transfer the drive force causes,
    which depends on the acceleration left after resistance and the slope.
    """
    gear = powertrain.select_gear(case.car, v)
    m_eff = powertrain.effective_mass(case.car, case.mass.total_kg, gear)
    resist = resistance_force(case, v) + slope_force(case, grade)
    return loads.traction_limit(case, v, resist, m_eff, grip_left)


def resistance_force(case: StraightLineCase, v: float) -> float:
    """Aerodynamic drag plus rolling resistance."""
    v_air = case.air_speed(v)
    state = case.aero_table.at(v_air)
    q = 0.5 * case.rho * v_air * v_air
    normal_load = case.mass.total_kg * G + q * state.cla
    return q * state.cda + resistance.rolling_resistance_force(case.cal, v, normal_load)


def net_force(case: StraightLineCase, v: float) -> float:
    drive = min(powertrain.drive_force(case.car, v), traction_limit(case, v))
    return drive - resistance_force(case, v)


def acceleration(case: StraightLineCase, v: float) -> float:
    gear = powertrain.select_gear(case.car, v)
    return net_force(case, v) / powertrain.effective_mass(
        case.car, case.mass.total_kg, gear
    )


def top_speed(case: StraightLineCase) -> tuple[float, str]:
    """Top speed in m/s and what limits it: ``"power"`` or ``"gearing"``.

    Power limited means drive force equals drag plus rolling resistance.
    Gearing limited means the engine reaches the rev limit in top gear first.
    """
    v_gearing = powertrain.gear_speed_limit(case.car, powertrain.gear_count(case.car))
    step = 0.05
    v = step
    while v < v_gearing:
        if net_force(case, v) <= 0.0:
            lo, hi = v - step, v
            for _ in range(60):
                mid = 0.5 * (lo + hi)
                if net_force(case, mid) > 0.0:
                    lo = mid
                else:
                    hi = mid
            return 0.5 * (lo + hi), "power"
        v += step
    return v_gearing, "gearing"


@dataclass(frozen=True)
class AccelerationRun:
    distance_m: tuple[float, ...]
    speed_m_s: tuple[float, ...]
    time_s: tuple[float, ...]
    gear: tuple[int, ...]

    def time_to(self, v_target: float) -> float | None:
        """Elapsed time on reaching ``v_target``, or None if the run never gets there."""
        for i in range(1, len(self.speed_m_s)):
            v0, v1 = self.speed_m_s[i - 1], self.speed_m_s[i]
            if v1 >= v_target:
                frac = (v_target - v0) / (v1 - v0)
                return self.time_s[i - 1] + frac * (self.time_s[i] - self.time_s[i - 1])
        return None


def acceleration_run(
    case: StraightLineCase,
    v_target: float,
    ds: float = 0.25,
    max_distance_m: float = 5000.0,
) -> AccelerationRun:
    """Standing-start run in distance steps (the C8 forward-pass update).

    Stops on reaching ``v_target``, when the car stops accelerating, or at
    ``max_distance_m``.
    """
    s, v, t = 0.0, 0.0, 0.0
    distance, speed, time = [s], [v], [t]
    gear = [powertrain.select_gear(case.car, v)]
    while v < v_target and s < max_distance_m:
        a = acceleration(case, v)
        if a <= 0.0:
            break
        v_next = (v * v + 2.0 * a * ds) ** 0.5
        t += 2.0 * ds / (v + v_next)
        s += ds
        v = v_next
        distance.append(s)
        speed.append(v)
        time.append(t)
        gear.append(powertrain.select_gear(case.car, v))
    return AccelerationRun(tuple(distance), tuple(speed), tuple(time), tuple(gear))
