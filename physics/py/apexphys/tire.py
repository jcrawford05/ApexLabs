"""C4. Tire grip.

The friction coefficient of one tire is

    mu = mu_ref * g_pressure * max(0.1, 1 - k_ls * (F_z - F_ref) / F_ref)

with ``mu_ref`` the compound's ``peak_grip_coeff`` at the reference load. The
load term is the load sensitivity: grip per newton falls as the load grows, so
the grip force ``mu * F_z`` still rises with load but ever more slowly. The
pressure term is ``g_pressure = 1 - k_p * (p - p_opt)^2`` on the cold absolute
pressure, a peak at ``p_opt`` that falls off on both sides. Temperature,
wear and wet effects arrive in phase P4.

The friction ellipse shares one tire's grip between cornering and
braking or traction.
"""

from apexphys.types import TireCompound

MIN_LOAD_FACTOR = 0.1  # keeps mu positive however extreme the load
MIN_PRESSURE_FACTOR = 0.1


def pressure_factor(tire: TireCompound, pressure_abs_pa: float) -> float:
    """g_pressure: 1 at the optimal cold absolute pressure, lower either side."""
    error = pressure_abs_pa - tire.optimal_pressure_pa
    return max(MIN_PRESSURE_FACTOR, 1.0 - tire.pressure_loss_per_pa2 * error * error)


def load_factor(tire: TireCompound, load_n: float) -> float:
    """Friction relative to ``mu_ref`` at one tire's normal load ``load_n``."""
    excess = (load_n - tire.reference_load_n) / tire.reference_load_n
    return max(MIN_LOAD_FACTOR, 1.0 - tire.load_sensitivity * excess)


def friction_coefficient(tire: TireCompound, pressure_abs_pa: float, load_n: float) -> float:
    """Friction coefficient of one tire at its normal load and cold absolute pressure."""
    return tire.peak_grip_coeff * pressure_factor(tire, pressure_abs_pa) * load_factor(
        tire, load_n
    )


def longitudinal_fraction(lateral_use: float) -> float:
    """Share of the grip left for braking or traction (friction ellipse).

    ``lateral_use`` is the lateral force as a fraction of the lateral limit.
    """
    return max(0.0, 1.0 - lateral_use * lateral_use) ** 0.5
