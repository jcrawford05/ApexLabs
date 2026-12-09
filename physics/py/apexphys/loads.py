"""C3. Axle loads: weight, downforce and longitudinal load transfer.

The car is a rigid body on two axles. Under a longitudinal acceleration
``a_x`` (positive forward) the centre of gravity height ``h`` moves load from
the front axle to the rear:

    dF = m * a_x * h / L
    F_front = static_front + front downforce - dF
    F_rear  = static_rear  + rear downforce  + dF

The total is always ``m g`` plus the downforce. Lateral transfer between the
left and right tires is not modelled; each axle's load is shared equally, and
the grip of an axle is ``mu(F/2) * F`` with the load sensitivity of C4.

The functions take the solver's ``StraightLineCase`` (they use its ``car``,
``mass``, ``aero_table``, ``ambient_pressure_pa``, ``air_speed`` and the
track-condition ``grip_scale``) without importing it. Downforce follows the
air speed, which differs from the ground speed in a wind.
"""

from apexphys import aero, tire
from apexphys.units import gauge_to_abs

TRACTION_ITERATIONS = 40
TRACTION_TOLERANCE_N = 1e-9


def transfer_n(case, a_x: float) -> float:
    """Load moved from the front axle to the rear at forward acceleration ``a_x``."""
    chassis = case.car.chassis
    return case.mass.total_kg * a_x * chassis.cg_height_m / chassis.wheelbase_m


def axle_loads(case, v: float, a_x: float = 0.0) -> tuple[float, float]:
    """(front, rear) axle load in newtons, never below zero."""
    front_down, rear_down = aero.axle_downforce(case.aero_table, case.air_speed(v))
    dF = transfer_n(case, a_x)
    front = case.mass.static_front_load_n + front_down - dF
    rear = case.mass.static_rear_load_n + rear_down + dF
    return max(0.0, front), max(0.0, rear)


def front_axle_grip(case, load_n: float) -> float:
    """Largest tire force of the front axle at axle load ``load_n``."""
    return _axle_grip(case, case.car.setup.pressure_front_pa, load_n)


def rear_axle_grip(case, load_n: float) -> float:
    """Largest tire force of the rear axle at axle load ``load_n``."""
    return _axle_grip(case, case.car.setup.pressure_rear_pa, load_n)


def _axle_grip(case, gauge_pa: float, load_n: float) -> float:
    pressure = gauge_to_abs(gauge_pa, case.ambient_pressure_pa)
    mu = tire.friction_coefficient(case.car.tire, pressure, 0.5 * load_n)
    return case.grip_scale * mu * load_n


def grip_capacity(case, v: float, a_x: float = 0.0) -> float:
    """Largest total tire force in one direction at speed ``v`` and acceleration ``a_x``."""
    front, rear = axle_loads(case, v, a_x)
    return front_axle_grip(case, front) + rear_axle_grip(case, rear)


def traction_limit(case, v: float, resistance_n: float, effective_mass_kg: float,
                   grip_left: float = 1.0) -> float:
    """Largest drive force the rear tires can transmit (rear-wheel drive).

    The drive force ``F`` accelerates the car at ``(F - R) / m_eff``, which
    loads the rear axle by ``k (F - R)`` with ``k = m h / (L m_eff)``. The
    limit is the fixed point ``F = grip_left * grip(S + k (F - R))``; the map
    is a contraction (its slope is about ``mu k``, well below one), so the
    iteration converges in a handful of steps.
    """
    _, rear_down = aero.axle_downforce(case.aero_table, case.air_speed(v))
    static = case.mass.static_rear_load_n + rear_down
    chassis = case.car.chassis
    k = case.mass.total_kg * chassis.cg_height_m / (chassis.wheelbase_m * effective_mass_kg)

    force = grip_left * rear_axle_grip(case, static)
    for _ in range(TRACTION_ITERATIONS):
        load = max(0.0, static + k * (force - resistance_n))
        new = grip_left * rear_axle_grip(case, load)
        if abs(new - force) <= TRACTION_TOLERANCE_N:
            return new
        force = new
    return force
