"""C2. Aerodynamic forces.

The car has three downforce elements: a front wing, a rear wing and the floor
(underbody), plus a drag-only body term. Wings follow the finite-wing relation
with a ground-effect factor on ride height. The floor has no user setting: its
downforce is an outcome of ride height, rake and the regulation era
(``floor_cl_scale``), and it collapses below a stall height.

Downforce compresses the suspension, which changes ride height, which changes
downforce, so each speed is solved as a fixed point (T5, first order). The
solver then reads a table of coefficients over speed (``AeroTable``), built
once per car and air density.
"""

import math
from dataclasses import dataclass, replace

from apexphys.types import AeroPackage, CarParams, Floor, Wing

MAX_ITERATIONS = 200
TOLERANCE_M = 1e-10
DAMPING = 0.7  # share of the new ride height taken on each iteration
MIN_RIDE_HEIGHT_M = 0.001
TABLE_STEP_M_S = 0.5
WING_MIN_HEIGHT_FRACTION = 0.4  # wing ground effect stops growing below this share of ref


# ------------------------------------------------------------------ elements


def wing_lift_coefficient(wing: Wing, alpha_rad: float, height_m: float) -> float:
    """C_L of a finite wing, clamped at stall, times the ground-effect factor."""
    slope = wing.lift_slope_per_rad / (
        1.0 + wing.lift_slope_per_rad / (math.pi * wing.aspect_ratio)
    )
    cl = slope * (min(alpha_rad, wing.stall_angle_rad) - wing.zero_lift_angle_rad)
    if wing.ref_height_m > 0.0:
        lowest = WING_MIN_HEIGHT_FRACTION * wing.ref_height_m
        lost = (wing.ref_height_m - max(height_m, lowest)) / wing.ref_height_m
        cl *= 1.0 + wing.ground_effect_gain * lost
    return cl


def wing_drag_coefficient(wing: Wing, cl: float) -> float:
    return wing.cd0 + cl * cl / (math.pi * wing.efficiency * wing.aspect_ratio)


def floor_curve(floor: Floor, height_m: float, rake_rad: float) -> float:
    """Ground-effect curve f: 1 at the reference height and rake, rising as the
    car gets lower down to the peak height, then collapsing to 0 below stall."""
    lost = (floor.ref_height_m - max(height_m, floor.peak_height_m)) / floor.ref_height_m
    rise = 1.0 + floor.ground_effect_gain * lost
    low = floor.stall_height_m - floor.collapse_width_m
    if height_m >= floor.stall_height_m:
        stall = 1.0
    elif height_m <= low:
        stall = 0.0
    else:
        x = (height_m - low) / floor.collapse_width_m
        stall = x * x * (3.0 - 2.0 * x)
    rake = max(0.0, 1.0 + floor.rake_gain_per_rad * (rake_rad - floor.ref_rake_rad))
    return rise * stall * rake


def era_floor_scale(car: CarParams) -> float:
    """The era's ``floor_cl_scale``; 1 when the era does not give one."""
    rule = car.era.rules.get("floor_cl_scale")
    return float(rule.value) if rule else 1.0


# --------------------------------------------------------------------- state


@dataclass(frozen=True)
class AeroState:
    """Coefficients (area times coefficient, m^2) and ride heights at one speed."""

    cla_front_wing: float
    cla_rear_wing: float
    cla_floor: float
    cla_floor_front: float  # the part of cla_floor that loads the front axle
    cda: float
    h_front_m: float  # dynamic ride heights
    h_rear_m: float
    stall_margin_m: float  # front ride height minus the floor stall height

    @property
    def cla_front(self) -> float:
        return self.cla_front_wing + self.cla_floor_front

    @property
    def cla_rear(self) -> float:
        return self.cla_rear_wing + self.cla_floor - self.cla_floor_front

    @property
    def cla(self) -> float:
        return self.cla_front_wing + self.cla_rear_wing + self.cla_floor


def _evaluate(
    car: CarParams,
    h_front_m: float,
    h_rear_m: float,
    drag_scale: float = 1.0,
    floor_scale: float = 1.0,
) -> AeroState:
    """``drag_scale`` and ``floor_scale`` are the track-condition factors of
    ``conditions.py`` (brake cooling drag, roughness on the floor)."""
    pkg, setup = car.aero, car.setup
    rake = math.atan((h_rear_m - h_front_m) / car.chassis.wheelbase_m)

    cl_fw = wing_lift_coefficient(pkg.front_wing, setup.front_wing_rad, h_front_m)
    cl_rw = wing_lift_coefficient(pkg.rear_wing, setup.rear_wing_rad, h_rear_m)
    cl_fl = (
        floor_scale
        * era_floor_scale(car)
        * pkg.floor.cl_ref
        * floor_curve(pkg.floor, h_front_m, rake)
    )

    cda = drag_scale * (
        pkg.body_drag_area_m2
        + pkg.front_wing.area_m2 * wing_drag_coefficient(pkg.front_wing, cl_fw)
        + pkg.rear_wing.area_m2 * wing_drag_coefficient(pkg.rear_wing, cl_rw)
        + pkg.floor.area_m2 * (pkg.floor.cd0 + pkg.floor.drag_k * cl_fl * cl_fl)
    )
    cla_fl = pkg.floor.area_m2 * cl_fl
    return AeroState(
        cla_front_wing=pkg.front_wing.area_m2 * cl_fw,
        cla_rear_wing=pkg.rear_wing.area_m2 * cl_rw,
        cla_floor=cla_fl,
        cla_floor_front=pkg.floor.aero_balance_front * cla_fl,
        cda=cda,
        h_front_m=h_front_m,
        h_rear_m=h_rear_m,
        stall_margin_m=h_front_m - pkg.floor.stall_height_m,
    )


def static_state(car: CarParams) -> AeroState:
    """Coefficients at the static ride heights (no downforce compression)."""
    return _evaluate(car, car.setup.front_ride_height_m, car.setup.rear_ride_height_m)


def solve_state(
    car: CarParams,
    rho: float,
    v_air: float,
    drag_scale: float = 1.0,
    floor_scale: float = 1.0,
) -> AeroState:
    """Coefficients at ``v_air`` with the ride height the downforce leaves.

    Fixed-point iteration on the two dynamic ride heights, damped. The loop
    gain is small (a few tenths) for sensible stiffness, so it converges in
    tens of iterations; if it did not, the last iterate is returned.
    """
    setup, chassis = car.setup, car.chassis
    q = 0.5 * rho * v_air * v_air
    h_f, h_r = setup.front_ride_height_m, setup.rear_ride_height_m
    state = _evaluate(car, h_f, h_r, drag_scale, floor_scale)
    if q == 0.0:
        return state
    for _ in range(MAX_ITERATIONS):
        force_front = q * state.cla_front
        force_rear = q * state.cla_rear
        new_f = max(MIN_RIDE_HEIGHT_M, setup.front_ride_height_m - force_front / chassis.front_ride_stiffness_n_per_m)
        new_r = max(MIN_RIDE_HEIGHT_M, setup.rear_ride_height_m - force_rear / chassis.rear_ride_stiffness_n_per_m)
        step = max(abs(new_f - h_f), abs(new_r - h_r))
        h_f += DAMPING * (new_f - h_f)
        h_r += DAMPING * (new_r - h_r)
        state = _evaluate(car, h_f, h_r, drag_scale, floor_scale)
        if step < TOLERANCE_M:
            break
    return state


# ------------------------------------------------------------------- table


@dataclass(frozen=True)
class AeroTable:
    """Coefficients over speed for one car and air density.

    Forces are rho/2 v^2 times a slowly varying coefficient, so the table
    stores the coefficients (not the forces) and interpolates them linearly;
    beyond the last speed it solves directly.
    """

    car: CarParams
    rho: float
    step_m_s: float
    states: tuple[AeroState, ...]
    drag_scale: float = 1.0
    floor_scale: float = 1.0

    @property
    def v_max_m_s(self) -> float:
        return self.step_m_s * (len(self.states) - 1)

    def at(self, v_air: float) -> AeroState:
        if v_air >= self.v_max_m_s:
            return solve_state(self.car, self.rho, v_air, self.drag_scale, self.floor_scale)
        position = max(v_air, 0.0) / self.step_m_s
        i = int(position)
        frac = position - i
        a, b = self.states[i], self.states[i + 1]
        mix = lambda x, y: x + frac * (y - x)  # noqa: E731
        return AeroState(
            cla_front_wing=mix(a.cla_front_wing, b.cla_front_wing),
            cla_rear_wing=mix(a.cla_rear_wing, b.cla_rear_wing),
            cla_floor=mix(a.cla_floor, b.cla_floor),
            cla_floor_front=mix(a.cla_floor_front, b.cla_floor_front),
            cda=mix(a.cda, b.cda),
            h_front_m=mix(a.h_front_m, b.h_front_m),
            h_rear_m=mix(a.h_rear_m, b.h_rear_m),
            stall_margin_m=mix(a.stall_margin_m, b.stall_margin_m),
        )


def build_table(
    car: CarParams,
    rho: float,
    v_max_m_s: float,
    drag_scale: float = 1.0,
    floor_scale: float = 1.0,
) -> AeroTable:
    count = int(math.ceil(v_max_m_s / TABLE_STEP_M_S)) + 2
    states = tuple(
        solve_state(car, rho, i * TABLE_STEP_M_S, drag_scale, floor_scale)
        for i in range(count)
    )
    return AeroTable(car, rho, TABLE_STEP_M_S, states, drag_scale, floor_scale)


def _q(table: AeroTable, v_air: float) -> float:
    return 0.5 * table.rho * v_air * v_air


def drag_force(table: AeroTable, v_air: float) -> float:
    return _q(table, v_air) * table.at(v_air).cda


def downforce(table: AeroTable, v_air: float) -> float:
    return _q(table, v_air) * table.at(v_air).cla


def axle_downforce(table: AeroTable, v_air: float) -> tuple[float, float]:
    """(front, rear) downforce in newtons."""
    s, q = table.at(v_air), _q(table, v_air)
    return q * s.cla_front, q * s.cla_rear


def floor_downforce(table: AeroTable, v_air: float) -> float:
    return _q(table, v_air) * table.at(v_air).cla_floor


def stall_margin(table: AeroTable, v_air: float) -> float:
    """Front ride height above the floor stall height at this speed, in metres."""
    return table.at(v_air).stall_margin_m


# ------------------------------------------------------------------- helpers


def lumped_package(
    name: str,
    mass_kg: float,
    drag_area_m2: float,
    downforce_area_m2: float,
    aero_balance_front: float,
) -> AeroPackage:
    """A package with constant coefficients: no wings, no ground effect, no stall.

    Gives exactly the given ``C_D A``, ``C_L A`` and front share at every speed
    and ride height. For tests of the other modules and for a simple baseline.
    """
    wing = Wing(0.0, 3.0, 0.85, 0.0, 0.0, 1.0, 2.0 * math.pi, 0.0, 0.0)
    floor = Floor(
        area_m2=1.0,
        cl_ref=downforce_area_m2,
        cd0=drag_area_m2,
        drag_k=0.0,
        aero_balance_front=aero_balance_front,
        ref_height_m=0.031,
        peak_height_m=0.0,
        stall_height_m=0.0,
        collapse_width_m=1.0,
        ground_effect_gain=0.0,
        ref_rake_rad=0.0,
        rake_gain_per_rad=0.0,
    )
    return AeroPackage(name, mass_kg, wing, wing, floor, 0.0)


def without_aero(pkg: AeroPackage) -> AeroPackage:
    """The same package with no drag and no downforce."""
    zero = lambda w: replace(w, area_m2=0.0)  # noqa: E731
    return replace(
        pkg,
        front_wing=zero(pkg.front_wing),
        rear_wing=zero(pkg.rear_wing),
        floor=replace(pkg.floor, area_m2=0.0),
        body_drag_area_m2=0.0,
    )


def scale_downforce(pkg: AeroPackage, factor: float) -> AeroPackage:
    """Scale every downforce element's area (and so its induced drag) by ``factor``."""
    return replace(
        pkg,
        front_wing=replace(pkg.front_wing, area_m2=pkg.front_wing.area_m2 * factor),
        rear_wing=replace(pkg.rear_wing, area_m2=pkg.rear_wing.area_m2 * factor),
        floor=replace(pkg.floor, area_m2=pkg.floor.area_m2 * factor),
    )
