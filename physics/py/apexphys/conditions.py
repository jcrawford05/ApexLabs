"""Track conditions: rain, track temperature, surface, wind, wear and brake cooling.

PLACEHOLDER MODEL. Every Weather, Surface and Simulation setting on the Track
Setup screen changes the result, but the sizes of the effects are rough
estimates ([CAL] in ``calibration.json`` and ``tire_compounds.json``), not
physics or data. They stand in until the Second Tier models replace them: T1
tire temperature and wear, T8 wet running and hydroplaning, T7 wind.

Grip. One factor multiplies every tire's friction coefficient (C4), so
cornering, traction and braking all respond together:

    grip = wet(compound, rain) * track_temp(compound, T_track, rain)
         * surface(state, roughness) * evolution(lap) * wear(compound, lap)

* wet: each compound has a factor for dry, damp and wet. Rain intensity 0 is
  dry, ``damp_rain_frac`` is damp and ``wet_rain_frac`` is wet, with straight
  lines between; above wet the factor falls on to ``standing_water_factor``
  times the wet value at 100 % rain.
* track_temp: ``1 - k (T - T_opt)^2``, floored, with each compound's own
  optimum; water on the track takes the effect away as the rain rises to wet.
* surface: the Green / Rubbered-in / Dusty factor times ``1 - loss * roughness``.
* evolution: with track evolution on, grip rises a little for each lap
  already run, up to a cap. It has no effect on a one-lap run.
* wear: each lap already run costs the compound ``grip_loss_per_lap``.

Aero. Roughness unsettles the floor (floor downforce times ``1 - loss *
roughness``) and the brake cooling ducts change the drag (Closed / Standard /
Open). Closed ducts also cut the braking force the brakes can use, standing in
for brake fade.

Wind blows from ``wind_from_rad`` (a fixed compass direction; the app has no
wind direction setting). The car meets an air speed of its ground speed plus
the headwind component along its heading, which comes from the track outline.
Tracks without an outline get no wind effect.

The tire temperature channel is a display placeholder: it does not feed back
into the grip.
"""

import math

from apexphys.types import (
    BRAKE_COOLING,
    GRIP_STATES,
    CarParams,
    ConditionsCalibration,
    Environment,
    TireCompound,
)
from apexphys.units import G


def _clamp01(x: float) -> float:
    return min(1.0, max(0.0, x))


def wet_grip_factor(tire: TireCompound, cal: ConditionsCalibration, rain_frac: float) -> float:
    """Grip factor of ``tire`` at rain intensity ``rain_frac`` (0..1)."""
    dry, damp, wet = tire.wet_grip_factors
    r = _clamp01(rain_frac)
    if r <= cal.damp_rain_frac:
        return dry + (damp - dry) * r / cal.damp_rain_frac
    if r <= cal.wet_rain_frac:
        f = (r - cal.damp_rain_frac) / (cal.wet_rain_frac - cal.damp_rain_frac)
        return damp + (wet - damp) * f
    f = (r - cal.wet_rain_frac) / (1.0 - cal.wet_rain_frac)
    return wet * (1.0 + (cal.standing_water_factor - 1.0) * f)


def wetness(cal: ConditionsCalibration, rain_frac: float) -> float:
    """0 on a dry track, 1 from ``wet_rain_frac`` up."""
    return _clamp01(rain_frac / cal.wet_rain_frac)


def track_temp_factor(tire: TireCompound, cal: ConditionsCalibration, env: Environment) -> float:
    """Grip factor from the track temperature, 1 at the compound's optimum."""
    error = env.track_temp_k - tire.optimal_track_temp_k
    dry_factor = max(cal.track_temp_min_factor, 1.0 - cal.track_temp_loss_per_k2 * error * error)
    return 1.0 + (dry_factor - 1.0) * (1.0 - wetness(cal, env.rain_frac))


def surface_factor(cal: ConditionsCalibration, env: Environment) -> float:
    """Grip factor of the track state (Green, Rubbered-in, Dusty) and roughness."""
    state = cal.grip_state_factors[GRIP_STATES.index(env.grip_state)]
    return state * (1.0 - cal.roughness_grip_loss * _clamp01(env.roughness_frac))


def evolution_factor(cal: ConditionsCalibration, env: Environment, lap_index: int) -> float:
    """Grip gained by rubber laid down over the ``lap_index`` laps already run."""
    if not env.track_evolution:
        return 1.0
    return 1.0 + min(cal.evolution_max_gain, cal.evolution_gain_per_lap * lap_index)


def wear_factor(tire: TireCompound, lap_index: int) -> float:
    """Grip left after ``lap_index`` laps on the same set."""
    return max(0.0, 1.0 - tire.grip_loss_per_lap * lap_index)


def grip_factor(
    car: CarParams, env: Environment, cal: ConditionsCalibration, lap_index: int = 0
) -> float:
    """The one factor on every tire's friction coefficient (see the module notes)."""
    tire = car.tire
    return (
        wet_grip_factor(tire, cal, env.rain_frac)
        * track_temp_factor(tire, cal, env)
        * surface_factor(cal, env)
        * evolution_factor(cal, env, lap_index)
        * wear_factor(tire, lap_index)
    )


def drag_factor(car: CarParams, cal: ConditionsCalibration) -> float:
    """Drag factor of the brake cooling ducts."""
    return cal.brake_cooling_drag_factors[BRAKE_COOLING.index(car.setup.brake_cooling)]


def brake_force_factor(car: CarParams, cal: ConditionsCalibration) -> float:
    """Share of the tire-limited braking force the brakes can use (brake fade)."""
    return cal.brake_cooling_brake_factors[BRAKE_COOLING.index(car.setup.brake_cooling)]


def floor_factor(cal: ConditionsCalibration, env: Environment) -> float:
    """Floor downforce factor from the track roughness."""
    return 1.0 - cal.roughness_floor_loss * _clamp01(env.roughness_frac)


def headwind_m_s(env: Environment, cal: ConditionsCalibration, heading_rad: float) -> float:
    """Wind component against a car heading ``heading_rad``.

    The heading is the angle of travel from the +x (east) axis towards +y
    (north). Positive is a headwind, negative a tailwind.
    """
    return env.wind_speed_m_s * math.sin(heading_rad + cal.wind_from_rad)


def fuel_after_laps(
    start_fuel_kg: float, cal: ConditionsCalibration, lap_length_m: float, laps: int
) -> float:
    """Fuel left after ``laps`` laps, never below zero."""
    return max(0.0, start_fuel_kg - cal.fuel_burn_kg_per_m * lap_length_m * laps)


def tire_temperature_k(
    tire: TireCompound,
    env: Environment,
    cal: ConditionsCalibration,
    a_x_m_s2: float,
    a_y_m_s2: float,
) -> float:
    """Placeholder tire temperature: the compound's optimum, hotter under load,
    shifted with the track temperature and cooled by rain."""
    load_g = math.hypot(a_x_m_s2, a_y_m_s2) / G
    return (
        tire.optimal_temp_k
        + cal.tire_temp_k_per_g * (load_g - cal.tire_temp_reference_g)
        + cal.tire_temp_track_coupling * (env.track_temp_k - tire.optimal_track_temp_k)
        - cal.tire_temp_rain_cooling_k * _clamp01(env.rain_frac)
    )
