"""Display values for the Setup screen, computed from the model (SI)."""

import math
from dataclasses import dataclass

from apexphys import aero, braking, powertrain, units
from apexphys.straight_line import make_case, resistance_force, top_speed
from apexphys.types import Calibration, CarParams, Environment


FLOOR_REFERENCE_SPEED_M_S = units.kmh_to_ms(250.0)
BRAKE_REFERENCE_SPEED_M_S = units.kmh_to_ms(250.0)


@dataclass(frozen=True)
class Readouts:
    car_mass_kg: float  # without fuel
    total_mass_kg: float  # with fuel
    min_mass_kg: float
    mandatory_ballast_kg: float
    overweight_kg: float
    front_weight_fraction: float
    rake_rad: float
    drag_area_m2: float  # C_D A at the static ride heights
    floor_load_n: float  # floor downforce at the reference speed (calculated)
    floor_load_fraction: float  # share of the total downforce
    floor_stall_margin_m: float  # front ride height above the stall height at top speed
    max_deceleration_m_s2: float  # straight line braking at the reference speed, flat road
    brake_bias_front: float  # the setup
    ideal_brake_bias_front: float  # bias at which both axles reach their limit together
    brake_balance: str  # "front lock", "balanced" or "rear lock"
    air_density_kg_m3: float
    peak_power_w: float
    top_gear_speed_m_s: float  # at the rev limit in top gear
    top_speed_m_s: float
    top_speed_limit: str  # "power" or "gearing"


def rake_rad(car: CarParams) -> float:
    setup = car.setup
    return math.atan(
        (setup.rear_ride_height_m - setup.front_ride_height_m) / car.chassis.wheelbase_m
    )


def compute_readouts(
    car: CarParams, env: Environment, cal: Calibration, fuel_kg: float
) -> Readouts:
    case = make_case(car, env, cal, fuel_kg)
    v_top, limit = top_speed(case)
    state = case.aero_table.at(FLOOR_REFERENCE_SPEED_M_S)
    floor_fraction = state.cla_floor / state.cla if state.cla > 0.0 else 0.0
    v_brake = BRAKE_REFERENCE_SPEED_M_S
    stop = braking.brake_state(case, v_brake, resistance_force(case, v_brake))
    bias = car.setup.brake_bias_front
    return Readouts(
        car_mass_kg=case.mass.car_mass_kg,
        total_mass_kg=case.mass.total_kg,
        min_mass_kg=case.mass.min_mass_kg,
        mandatory_ballast_kg=case.mass.mandatory_ballast_kg,
        overweight_kg=case.mass.overweight_kg,
        front_weight_fraction=case.mass.front_fraction,
        rake_rad=rake_rad(car),
        drag_area_m2=aero.static_state(car).cda,
        floor_load_n=aero.floor_downforce(case.aero_table, FLOOR_REFERENCE_SPEED_M_S),
        floor_load_fraction=floor_fraction,
        floor_stall_margin_m=aero.stall_margin(case.aero_table, v_top),
        max_deceleration_m_s2=(stop.force_n + resistance_force(case, v_brake)) / case.mass.total_kg,
        brake_bias_front=bias,
        ideal_brake_bias_front=stop.ideal_bias_front,
        brake_balance=braking.balance(stop, bias),
        air_density_kg_m3=case.rho,
        peak_power_w=powertrain.peak_power(car),
        top_gear_speed_m_s=powertrain.gear_speed_limit(car, powertrain.gear_count(car)),
        top_speed_m_s=v_top,
        top_speed_limit=limit,
    )
