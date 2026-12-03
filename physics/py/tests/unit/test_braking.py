from dataclasses import replace

import pytest

from apexphys import aero, braking, loads
from apexphys.mass import mass_properties
from apexphys.solver import max_deceleration
from apexphys.straight_line import make_case, resistance_force
from apexphys.units import G
from conftest import flat_grip, lumped

FUEL_KG = 30.0
MU = 1.65  # Medium compound


def with_bias(car, bias):
    return replace(car, setup=replace(car.setup, brake_bias_front=bias))


def bare_flat(car):
    """No aero, constant mu, no load transfer, bias at the static load split."""
    front = mass_properties(car, FUEL_KG).front_fraction
    car = replace(flat_grip(car), aero=aero.without_aero(car.aero))
    return with_bias(replace(car, chassis=replace(car.chassis, cg_height_m=0.0)), front)


@pytest.fixture(scope="module")
def flat_case(car, env, cal):
    return make_case(flat_grip(lumped(car)), env, cal, FUEL_KG)


def state(case, v, bias=None, grip_left=1.0):
    return braking.brake_state(case, v, resistance_force(case, v), grip_left, bias)


def test_braking_is_mu_g_at_the_ideal_bias_without_aero_or_transfer(car, env, cal):
    case = make_case(bare_flat(car), env, replace(cal, c_rr0=0.0, c_rr2_s2_per_m2=0.0), FUEL_KG)
    for v in (5.0, 40.0, 90.0):
        s = braking.brake_state(case, v, 0.0)
        assert s.force_n == pytest.approx(MU * case.mass.total_kg * G)
        assert s.ideal_bias_front == pytest.approx(case.car.setup.brake_bias_front)


def test_front_heavy_bias_limits_the_front_and_light_bias_the_rear(flat_case):
    car = flat_case.car
    for bias, axle in ((0.75, "front"), (0.35, "rear")):
        case = replace(flat_case, car=with_bias(car, bias))
        assert state(case, 60.0).limiting_axle == axle


def test_axle_forces_follow_the_bias_and_the_limiting_axle_is_at_its_grip(flat_case):
    for bias in (0.35, 0.75):
        case = replace(flat_case, car=with_bias(flat_case.car, bias))
        s = state(case, 60.0)
        assert s.front_force_n == pytest.approx(bias * s.force_n)
        assert s.rear_force_n == pytest.approx((1.0 - bias) * s.force_n)
        if s.limiting_axle == "front":
            assert s.front_force_n == pytest.approx(loads.front_axle_grip(case, s.front_load_n))
            assert s.rear_force_n < loads.rear_axle_grip(case, s.rear_load_n)
        else:
            assert s.rear_force_n == pytest.approx(loads.rear_axle_grip(case, s.rear_load_n))
            assert s.front_force_n < loads.front_axle_grip(case, s.front_load_n)


def test_force_peaks_at_the_ideal_bias_and_falls_either_side(flat_case):
    biases = [0.30 + 0.01 * i for i in range(0, 61)]
    forces = [
        state(replace(flat_case, car=with_bias(flat_case.car, b)), 70.0).force_n for b in biases
    ]
    peak = forces.index(max(forces))
    assert all(b >= a for a, b in zip(forces[: peak + 1], forces[1 : peak + 1]))
    assert all(b <= a for a, b in zip(forces[peak:], forces[peak + 1 :]))
    best = state(replace(flat_case, car=with_bias(flat_case.car, biases[peak])), 70.0)
    assert best.ideal_bias_front == pytest.approx(biases[peak], abs=0.01)


def test_loads_at_the_limit_conserve_weight_plus_downforce_and_shift_forward(flat_case):
    v = 70.0
    s = state(flat_case, v)
    total = flat_case.mass.total_kg * G + aero.downforce(flat_case.aero_table, v)
    assert s.front_load_n + s.rear_load_n == pytest.approx(total)
    front0, rear0 = loads.axle_loads(flat_case, v)
    assert s.front_load_n > front0 and s.rear_load_n < rear0


def test_force_is_a_fixed_point_of_the_load_transfer_map(flat_case):
    v = 55.0
    resist = resistance_force(flat_case, v)
    s = state(flat_case, v)
    a_x = -(s.force_n + resist) / flat_case.mass.total_kg
    front_load, rear_load = loads.axle_loads(flat_case, v, a_x)
    beta = flat_case.car.setup.brake_bias_front
    expected = min(
        loads.front_axle_grip(flat_case, front_load) / beta,
        loads.rear_axle_grip(flat_case, rear_load) / (1.0 - beta),
    )
    assert s.force_n == pytest.approx(expected, rel=1e-9)


def test_downforce_raises_deceleration_at_speed_and_it_falls_toward_mu_g(car, env, cal):
    case = make_case(flat_grip(lumped(car)), env, cal, FUEL_KG)
    bare = make_case(
        replace(flat_grip(car), aero=aero.without_aero(car.aero)), env, cal, FUEL_KG
    )
    for v in (30.0, 60.0, 90.0):
        assert max_deceleration(case, v, 0.0) > max_deceleration(bare, v, 0.0)
    decel = [max_deceleration(case, v, 0.0) for v in (5.0, 20.0, 40.0, 60.0, 90.0)]
    assert all(b > a for a, b in zip(decel, decel[1:]))
    # At low speed the downforce and drag vanish, leaving a deceleration near mu g.
    assert max_deceleration(case, 1.0, 0.0) == pytest.approx(MU * G, rel=0.06)


def test_lateral_demand_scales_braking_by_the_ellipse_factor(car, env, cal):
    case = make_case(bare_flat(car), env, replace(cal, c_rr0=0.0, c_rr2_s2_per_m2=0.0), FUEL_KG)
    full = braking.brake_state(case, 50.0, 0.0).force_n
    assert braking.brake_state(case, 50.0, 0.0, grip_left=0.8).force_n == pytest.approx(0.8 * full)
    assert braking.brake_state(case, 50.0, 0.0, grip_left=0.0).force_n == 0.0


def test_deceleration_uses_the_plain_mass(flat_case):
    v = 60.0
    s = state(flat_case, v)
    expected = (s.force_n + resistance_force(flat_case, v)) / flat_case.mass.total_kg
    assert max_deceleration(flat_case, v, 0.0) == pytest.approx(expected)


def test_balance_classification(flat_case):
    s = state(flat_case, 70.0)
    ideal = s.ideal_bias_front
    assert braking.balance(s, ideal) == "balanced"
    assert braking.balance(s, ideal + 0.05) == "front lock"
    assert braking.balance(s, ideal - 0.05) == "rear lock"
    assert braking.balance(s, ideal + 0.5 * braking.BALANCE_TOLERANCE) == "balanced"


def test_extreme_biases_do_not_divide_by_zero(flat_case):
    for bias in (0.0, 1.0):
        s = state(replace(flat_case, car=with_bias(flat_case.car, bias)), 60.0)
        assert 0.0 < s.force_n < float("inf")
