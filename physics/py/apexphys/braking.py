"""C7. Braking: brake bias, axle limits and the largest braking force.

The brakes split the braking force ``F_b`` by the bias ``beta`` (front share).
Each axle's tires can transmit only so much, ``G_f(F_zf)`` and ``G_r(F_zr)``
from C3 and C4, so the most the car can brake with is

    F_b,max = min(G_f / beta, G_r / (1 - beta)),

the axle that reaches its limit first being the limiting axle. The track
conditions scale that by ``brake_force_scale`` (closed brake ducts stand in
for fade, conditions.py). The axle loads
depend on the deceleration, which in turn depends on the force, so the limit is
the fixed point of that map. Braking moves load forward by ``m a h / L``; the
map has slope about ``mu h / (L beta)``, well below one, so it converges fast.

The deceleration uses the plain mass, not the effective mass of C5. The brake
torque acts on the wheels directly, so the wheel inertia is slowed by the brake
and never loads the contact patch, and the engine is not driving the wheels
while braking. The tire force that must be gripped is ``m a - R`` with ``R``
the drag and rolling resistance, which help the car slow down.

The friction ellipse takes ``grip_left`` from the cornering demand; both axles
use the same fraction (the lateral force is shared in proportion to the axle
loads).
"""

from dataclasses import dataclass

from apexphys import loads

BRAKE_ITERATIONS = 60
BRAKE_TOLERANCE_N = 1e-9
BALANCE_TOLERANCE = 0.015  # bias band around the ideal that counts as balanced


@dataclass(frozen=True)
class BrakeState:
    force_n: float  # largest braking force the tires can transmit
    front_force_n: float  # share taken by the front axle
    rear_force_n: float
    front_load_n: float  # axle loads at that deceleration
    rear_load_n: float
    limiting_axle: str  # "front" or "rear"

    @property
    def ideal_bias_front(self) -> float:
        """Bias at which both axles reach their limit together: the load split."""
        total = self.front_load_n + self.rear_load_n
        return self.front_load_n / total if total > 0.0 else 0.5


def brake_state(
    case,
    v: float,
    resistance_n: float,
    grip_left: float = 1.0,
    bias_front: float | None = None,
) -> BrakeState:
    """Largest braking force at speed ``v`` and the axle that limits it.

    ``resistance_n`` is the drag plus rolling resistance at ``v``, which adds
    to the deceleration. ``bias_front`` defaults to the car's setup.
    """
    beta = case.car.setup.brake_bias_front if bias_front is None else bias_front
    mass = case.mass.total_kg

    def limits(force: float) -> tuple[float, float, float, float]:
        a_x = -(force + resistance_n) / mass
        front_load, rear_load = loads.axle_loads(case, v, a_x)
        front = grip_left * loads.front_axle_grip(case, front_load)
        rear = grip_left * loads.rear_axle_grip(case, rear_load)
        by_front = front / beta if beta > 0.0 else float("inf")
        by_rear = rear / (1.0 - beta) if beta < 1.0 else float("inf")
        return by_front, by_rear, front_load, rear_load

    force = 0.0
    for _ in range(BRAKE_ITERATIONS):
        by_front, by_rear, _, _ = limits(force)
        new = case.brake_force_scale * min(by_front, by_rear)
        if abs(new - force) <= BRAKE_TOLERANCE_N:
            force = new
            break
        force = new
    by_front, by_rear, front_load, rear_load = limits(force)
    return BrakeState(
        force_n=force,
        front_force_n=beta * force,
        rear_force_n=(1.0 - beta) * force,
        front_load_n=front_load,
        rear_load_n=rear_load,
        limiting_axle="front" if by_front <= by_rear else "rear",
    )


def balance(state: BrakeState, bias_front: float) -> str:
    """"front lock", "balanced" or "rear lock", from the bias against the ideal."""
    ideal = state.ideal_bias_front
    if bias_front > ideal + BALANCE_TOLERANCE:
        return "front lock"
    if bias_front < ideal - BALANCE_TOLERANCE:
        return "rear lock"
    return "balanced"
