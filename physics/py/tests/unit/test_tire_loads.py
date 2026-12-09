import math
from dataclasses import replace

import pytest

from apexphys import aero, loads, tire, units
from apexphys.solver import corner_speed_limit
from apexphys.straight_line import make_case
from apexphys.units import G
from conftest import flat_grip, lumped

FUEL_KG = 30.0


@pytest.fixture(scope="module")
def compound(car):
    return car.tire


@pytest.fixture(scope="module")
def case(car, env, cal):
    return make_case(car, env, cal, FUEL_KG)


# ----------------------------------------------------------------- C4 tire


def test_friction_at_reference_load_and_optimal_pressure_is_mu_ref(compound):
    mu = tire.friction_coefficient(compound, compound.optimal_pressure_pa, compound.reference_load_n)
    assert mu == pytest.approx(compound.peak_grip_coeff)


def test_friction_falls_with_load_linearly(compound):
    p = compound.optimal_pressure_pa
    f_ref = compound.reference_load_n
    k = compound.load_sensitivity
    mu = tire.friction_coefficient(compound, p, 1.5 * f_ref)
    assert mu == pytest.approx(compound.peak_grip_coeff * (1.0 - 0.5 * k))
    assert mu < tire.friction_coefficient(compound, p, f_ref)


def test_zero_load_sensitivity_gives_constant_friction(compound):
    flat = replace(compound, load_sensitivity=0.0)
    p = flat.optimal_pressure_pa
    assert tire.friction_coefficient(flat, p, 500.0) == tire.friction_coefficient(flat, p, 9000.0)


def test_grip_force_rises_with_load_but_is_concave(compound):
    p = compound.optimal_pressure_pa
    loads_n = [1000.0 * i for i in range(1, 10)]
    force = [tire.friction_coefficient(compound, p, f) * f for f in loads_n]
    gain = [b - a for a, b in zip(force, force[1:])]
    assert all(g > 0.0 for g in gain)
    assert all(b < a for a, b in zip(gain, gain[1:]))


def test_load_factor_never_reaches_zero(compound):
    assert tire.load_factor(compound, 1e9) == tire.MIN_LOAD_FACTOR
    assert tire.friction_coefficient(compound, compound.optimal_pressure_pa, 1e9) > 0.0


def test_pressure_factor_peaks_at_the_optimum_and_is_symmetric(compound):
    p_opt = compound.optimal_pressure_pa
    assert tire.pressure_factor(compound, p_opt) == 1.0
    delta = units.psi_to_pa(3.0)
    below = tire.pressure_factor(compound, p_opt - delta)
    above = tire.pressure_factor(compound, p_opt + delta)
    assert below == pytest.approx(above)
    assert below == pytest.approx(1.0 - compound.pressure_loss_per_pa2 * delta**2)
    assert below < 1.0


def test_optimal_pressure_is_stored_absolute(data):
    medium = data.tire_compounds["Medium Compound"]
    expected = units.psi_to_pa(22.0) + units.STANDARD_SEA_LEVEL_PRESSURE_PA
    assert medium.optimal_pressure_pa == pytest.approx(expected)


def test_ambient_pressure_shifts_the_tire_pressure_used(car, env, cal):
    # Same gauge setting at altitude is a lower absolute pressure, so a
    # different pressure factor; the case carries the ambient pressure.
    sea = make_case(car, env, cal, FUEL_KG)
    high = make_case(car, replace(env, sea_level_pressure_pa=0.9 * env.sea_level_pressure_pa), cal, FUEL_KG)
    assert high.ambient_pressure_pa == pytest.approx(0.9 * sea.ambient_pressure_pa)
    assert loads.front_axle_grip(high, 8000.0) != loads.front_axle_grip(sea, 8000.0)


# ------------------------------------------------------------ C3 axle loads


@pytest.mark.parametrize("v", [0.0, 30.0, 80.0])
@pytest.mark.parametrize("a_x", [-45.0, 0.0, 12.0])
def test_axle_loads_sum_to_weight_plus_downforce(case, v, a_x):
    front, rear = loads.axle_loads(case, v, a_x)
    expected = case.mass.total_kg * G + aero.downforce(case.aero_table, v)
    assert front + rear == pytest.approx(expected)


def test_axle_loads_at_rest_are_the_static_loads(case):
    front, rear = loads.axle_loads(case, 0.0)
    assert front == pytest.approx(case.mass.static_front_load_n)
    assert rear == pytest.approx(case.mass.static_rear_load_n)


def test_acceleration_moves_load_to_the_rear_by_m_a_h_over_l(case):
    chassis = case.car.chassis
    a_x = 10.0
    front0, rear0 = loads.axle_loads(case, 40.0, 0.0)
    front, rear = loads.axle_loads(case, 40.0, a_x)
    shift = case.mass.total_kg * a_x * chassis.cg_height_m / chassis.wheelbase_m
    assert rear - rear0 == pytest.approx(shift)
    assert front0 - front == pytest.approx(shift)
    assert loads.transfer_n(case, -a_x) == pytest.approx(-shift)


def test_braking_loads_the_front_axle(case):
    front, rear = loads.axle_loads(case, 60.0, -40.0)
    front0, rear0 = loads.axle_loads(case, 60.0, 0.0)
    assert front > front0 and rear < rear0


def test_axle_load_is_never_negative(case):
    front, rear = loads.axle_loads(case, 0.0, -500.0)
    assert front >= 0.0 and rear == 0.0


def test_grip_capacity_is_the_sum_of_the_axle_grips(case):
    front, rear = loads.axle_loads(case, 50.0)
    assert loads.grip_capacity(case, 50.0) == pytest.approx(
        loads.front_axle_grip(case, front) + loads.rear_axle_grip(case, rear)
    )


def test_grip_capacity_with_flat_tires_is_mu_times_total_load(car, env, cal):
    flat = make_case(flat_grip(lumped(car)), env, cal, FUEL_KG)
    v = 70.0
    total = flat.mass.total_kg * G + aero.downforce(flat.aero_table, v)
    assert loads.grip_capacity(flat, v) == pytest.approx(flat.car.tire.peak_grip_coeff * total)


def test_load_sensitivity_lowers_grip_below_the_flat_value_at_high_load(car, env, cal):
    sens = make_case(lumped(car), env, cal, FUEL_KG)
    flat = make_case(flat_grip(lumped(car)), env, cal, FUEL_KG)
    v = 90.0  # per tire load well above the reference load
    assert loads.grip_capacity(sens, v) < loads.grip_capacity(flat, v)


# -------------------------------------------------------------- traction


def test_traction_limit_is_a_fixed_point_of_the_rear_grip_map(case):
    from apexphys.straight_line import resistance_force, traction_limit
    from apexphys import powertrain

    for v in (0.0, 20.0, 70.0):
        force = traction_limit(case, v)
        _, rear_down = aero.axle_downforce(case.aero_table, v)
        gear = powertrain.select_gear(case.car, v)
        m_eff = powertrain.effective_mass(case.car, case.mass.total_kg, gear)
        load = (
            case.mass.static_rear_load_n
            + rear_down
            + loads.transfer_n(case, (force - resistance_force(case, v)) / m_eff)
        )
        assert force == pytest.approx(loads.rear_axle_grip(case, load), rel=1e-9)


# ----------------------------------------------------------- corner limit


@pytest.mark.parametrize("radius_m", [25.0, 60.0, 150.0])
def test_corner_limit_balances_cornering_force_and_grip_capacity(case, radius_m):
    kappa = 1.0 / radius_m
    v = corner_speed_limit(case, kappa)
    assert math.isfinite(v)
    assert case.mass.total_kg * v * v * kappa == pytest.approx(
        loads.grip_capacity(case, v), rel=1e-9
    )


def test_load_sensitivity_helps_light_corners_and_hurts_loaded_ones(car, env, cal):
    # Below the reference load per tire the sensitive tire grips better than the
    # flat one at mu_ref; far above it, worse.
    sens = make_case(lumped(car), env, cal, FUEL_KG)
    flat = make_case(flat_grip(lumped(car)), env, cal, FUEL_KG)
    slow, fast = 1.0 / 40.0, 1.0 / 200.0
    assert corner_speed_limit(sens, slow) > corner_speed_limit(flat, slow)
    assert corner_speed_limit(sens, fast) < corner_speed_limit(flat, fast)
