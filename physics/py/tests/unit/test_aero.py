"""C2 aerodynamics: wings, floor, ride height coupling and the speed table."""

import math
from dataclasses import replace

import pytest

from apexphys import aero
from apexphys.types import RegulationRule, Wing
from conftest import lumped

RHO = 1.2
D = math.radians


def wing(**changes):
    base = Wing(
        area_m2=1.0,
        aspect_ratio=3.0,
        efficiency=0.85,
        cd0=0.03,
        zero_lift_angle_rad=D(-4.0),
        stall_angle_rad=D(20.0),
        lift_slope_per_rad=2.0 * math.pi,
        ground_effect_gain=0.0,
        ref_height_m=0.0,
    )
    return replace(base, **changes)


# ---------------------------------------------------------------------- wings


def test_infinite_wing_has_the_two_dimensional_lift_slope():
    w = wing(aspect_ratio=1e9)
    alpha = D(10.0)
    assert aero.wing_lift_coefficient(w, alpha, 0.1) == pytest.approx(
        2.0 * math.pi * (alpha - w.zero_lift_angle_rad)
    )


def test_finite_wing_lift_slope_is_reduced_by_the_aspect_ratio():
    w = wing()
    alpha = D(10.0)
    expected = 2.0 * math.pi / (1.0 + 2.0 / 3.0) * (alpha - w.zero_lift_angle_rad)
    assert aero.wing_lift_coefficient(w, alpha, 0.1) == pytest.approx(expected)


def test_no_lift_at_the_zero_lift_angle_and_only_profile_drag():
    w = wing()
    cl = aero.wing_lift_coefficient(w, w.zero_lift_angle_rad, 0.1)
    assert cl == pytest.approx(0.0, abs=1e-12)
    assert aero.wing_drag_coefficient(w, cl) == pytest.approx(w.cd0)


def test_induced_drag_is_cl_squared_over_pi_e_ar():
    w = wing()
    cl = 1.2
    assert aero.wing_drag_coefficient(w, cl) == pytest.approx(
        w.cd0 + cl**2 / (math.pi * 0.85 * 3.0)
    )


def test_wing_lift_is_clamped_at_the_stall_angle():
    w = wing()
    at_stall = aero.wing_lift_coefficient(w, w.stall_angle_rad, 0.1)
    assert aero.wing_lift_coefficient(w, D(35.0), 0.1) == pytest.approx(at_stall)
    assert aero.wing_lift_coefficient(w, D(10.0), 0.1) < at_stall


def test_wing_ground_effect_grows_as_the_ride_height_falls():
    w = wing(ground_effect_gain=0.5, ref_height_m=0.031)
    heights = [0.045, 0.031, 0.025, 0.020]
    lifts = [aero.wing_lift_coefficient(w, D(8.0), h) for h in heights]
    assert lifts == sorted(lifts)
    assert lifts[1] == pytest.approx(aero.wing_lift_coefficient(wing(), D(8.0), 0.031))


# ---------------------------------------------------------------------- floor


@pytest.fixture(scope="module")
def floor(car):
    return car.aero.floor


def test_floor_curve_is_one_at_the_reference_height_and_rake(floor):
    assert aero.floor_curve(floor, floor.ref_height_m, floor.ref_rake_rad) == pytest.approx(1.0)


def test_floor_curve_rises_as_the_car_gets_lower_until_the_peak(floor):
    heights = [floor.ref_height_m, 0.028, 0.026, floor.peak_height_m]
    values = [aero.floor_curve(floor, h, floor.ref_rake_rad) for h in heights]
    assert values == sorted(values)
    assert values[-1] > values[0]


def test_floor_curve_is_flat_between_peak_and_stall_height(floor):
    at_peak = aero.floor_curve(floor, floor.peak_height_m, floor.ref_rake_rad)
    at_stall = aero.floor_curve(floor, floor.stall_height_m, floor.ref_rake_rad)
    assert at_stall == pytest.approx(at_peak)


def test_floor_collapses_to_zero_below_the_stall_height(floor):
    low = floor.stall_height_m - floor.collapse_width_m
    values = [
        aero.floor_curve(floor, low + k * floor.collapse_width_m / 10.0, floor.ref_rake_rad)
        for k in range(11)
    ]
    assert values[0] == 0.0
    assert values == sorted(values)
    assert aero.floor_curve(floor, low - 0.005, floor.ref_rake_rad) == 0.0


def test_more_rake_gives_more_floor_downforce(floor):
    base = floor.ref_rake_rad
    assert aero.floor_curve(floor, 0.028, base + 0.005) > aero.floor_curve(floor, 0.028, base)
    assert aero.floor_curve(floor, 0.028, base - 100.0) == 0.0  # never negative


def with_era_scale(car, scale):
    rules = dict(car.era.rules)
    rules["floor_cl_scale"] = RegulationRule("floor_cl_scale", scale, "", "info", "model")
    return replace(car, era=replace(car.era, rules=rules))


def test_era_floor_scale_scales_the_floor_downforce_linearly(car):
    full = aero.static_state(car).cla_floor
    assert aero.static_state(with_era_scale(car, 0.5)).cla_floor == pytest.approx(0.5 * full)
    assert aero.static_state(with_era_scale(car, 0.0)).cla_floor == 0.0


def test_era_without_a_floor_scale_uses_one(car):
    assert "floor_cl_scale" not in car.era.rules
    assert aero.era_floor_scale(car) == 1.0


# ------------------------------------------------------------ the stock package


def test_stock_package_totals_match_the_lumped_sample_values(car):
    state = aero.static_state(car)
    assert state.cla == pytest.approx(2.9, abs=0.01)
    assert state.cda == pytest.approx(1.10, abs=0.01)
    assert state.cla_front / state.cla == pytest.approx(0.42, abs=0.01)


def test_wing_angle_changes_downforce_and_drag(car):
    def totals(front_deg, rear_deg):
        setup = replace(car.setup, front_wing_rad=D(front_deg), rear_wing_rad=D(rear_deg))
        state = aero.static_state(replace(car, setup=setup))
        return state.cla, state.cda

    cla_low, cda_low = totals(4.0, 6.0)
    cla_high, cda_high = totals(12.0, 18.0)
    assert cla_high > cla_low
    assert cda_high > cda_low


def test_rear_wing_moves_the_balance_back(car):
    def front_share(rear_deg):
        setup = replace(car.setup, rear_wing_rad=D(rear_deg))
        state = aero.static_state(replace(car, setup=setup))
        return state.cla_front / state.cla

    assert front_share(18.0) < front_share(6.0)


# ------------------------------------------------- ride height coupling (T5)


def test_solved_ride_height_is_the_static_height_minus_downforce_over_stiffness(car):
    v = 80.0
    state = aero.solve_state(car, RHO, v)
    q = 0.5 * RHO * v * v
    chassis, setup = car.chassis, car.setup
    assert state.h_front_m == pytest.approx(
        setup.front_ride_height_m - q * state.cla_front / chassis.front_ride_stiffness_n_per_m,
        abs=1e-8,
    )
    assert state.h_rear_m == pytest.approx(
        setup.rear_ride_height_m - q * state.cla_rear / chassis.rear_ride_stiffness_n_per_m,
        abs=1e-8,
    )


def test_ride_height_falls_with_speed(car):
    heights = [aero.solve_state(car, RHO, v).h_front_m for v in (0.0, 30.0, 60.0, 90.0)]
    assert heights[0] == car.setup.front_ride_height_m
    assert heights == sorted(heights, reverse=True)


def test_downforce_coefficient_grows_with_speed_through_ground_effect(car):
    cla = [aero.solve_state(car, RHO, v).cla for v in (0.0, 30.0, 60.0, 90.0)]
    assert cla == sorted(cla)
    assert cla[-1] > cla[0]


def test_downforce_still_rises_with_speed(car):
    table = aero.build_table(car, RHO, 100.0)
    forces = [aero.downforce(table, v) for v in range(0, 100, 5)]
    assert forces == sorted(forces)


def test_stiff_suspension_reproduces_the_static_state(car):
    stiff = replace(
        car,
        chassis=replace(
            car.chassis, front_ride_stiffness_n_per_m=1e12, rear_ride_stiffness_n_per_m=1e12
        ),
    )
    static = aero.static_state(car)
    state = aero.solve_state(stiff, RHO, 90.0)
    assert state.cla == pytest.approx(static.cla, rel=1e-6)
    assert state.cda == pytest.approx(static.cda, rel=1e-6)


def test_a_low_soft_car_stalls_the_floor_and_loses_downforce(car):
    soft = replace(
        car,
        setup=replace(car.setup, front_ride_height_m=0.022),
        chassis=replace(car.chassis, front_ride_stiffness_n_per_m=2e5),
    )
    assert aero.stall_margin(aero.build_table(soft, RHO, 100.0), 0.0) > 0.0
    state = aero.solve_state(soft, RHO, 90.0)
    assert state.stall_margin_m < 0.0
    assert state.cla_floor < 0.5 * aero.static_state(soft).cla_floor
    assert state.cla < aero.static_state(soft).cla


def test_stall_margin_falls_with_speed(car):
    table = aero.build_table(car, RHO, 100.0)
    margins = [aero.stall_margin(table, v) for v in range(0, 100, 10)]
    assert margins == sorted(margins, reverse=True)
    assert margins[0] == pytest.approx(car.setup.front_ride_height_m - car.aero.floor.stall_height_m)


# --------------------------------------------------------------------- table


def test_forces_are_dynamic_pressure_times_the_coefficients(car):
    table = aero.build_table(car, RHO, 100.0)
    v = 63.3
    state = table.at(v)
    q = 0.5 * RHO * v * v
    assert aero.drag_force(table, v) == pytest.approx(q * state.cda)
    assert aero.downforce(table, v) == pytest.approx(q * state.cla)
    front, rear = aero.axle_downforce(table, v)
    assert front + rear == pytest.approx(aero.downforce(table, v))
    assert aero.floor_downforce(table, v) == pytest.approx(q * state.cla_floor)


def test_table_matches_a_direct_solve_between_grid_points(car):
    table = aero.build_table(car, RHO, 100.0)
    for v in (7.3, 41.17, 66.66, 93.1):
        direct = aero.solve_state(car, RHO, v)
        assert table.at(v).cla == pytest.approx(direct.cla, rel=1e-3)
        assert table.at(v).cda == pytest.approx(direct.cda, rel=1e-3)


def test_table_solves_directly_beyond_its_last_speed(car):
    table = aero.build_table(car, RHO, 50.0)
    v = table.v_max_m_s + 20.0
    assert table.at(v) == aero.solve_state(car, RHO, v)


# ------------------------------------------------------------------- helpers


def test_lumped_package_has_constant_coefficients_at_any_speed_and_height(car):
    lumped_car = lumped(car, drag_area_m2=1.3, downforce_area_m2=3.1, aero_balance_front=0.4)
    for v in (0.0, 40.0, 90.0):
        state = aero.solve_state(lumped_car, RHO, v)
        assert state.cda == pytest.approx(1.3)
        assert state.cla == pytest.approx(3.1)
        assert state.cla_front / state.cla == pytest.approx(0.4)


def test_without_aero_has_no_drag_or_downforce(car):
    state = aero.solve_state(replace(car, aero=aero.without_aero(car.aero)), RHO, 80.0)
    assert state.cda == 0.0
    assert state.cla == 0.0


def test_scaling_the_downforce_elements_scales_the_downforce(car):
    base = aero.static_state(car)
    scaled = aero.static_state(replace(car, aero=aero.scale_downforce(car.aero, 2.0)))
    assert scaled.cla == pytest.approx(2.0 * base.cla)
    assert scaled.cda > base.cda
