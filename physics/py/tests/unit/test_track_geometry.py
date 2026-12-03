import json
import math
from dataclasses import replace

import pytest

from apexphys import powertrain
from apexphys.params import ParamError, load_track
from apexphys.solver import max_acceleration, max_deceleration
from apexphys.straight_line import make_case, slope_force
from apexphys.track import ELEVATION_SMOOTHING_M, discretise, outline_curvature, outline_grade
from apexphys.types import TrackModel, TrackSegment
from conftest import SAMPLE_TRACK, lumped

FIXTURES = SAMPLE_TRACK.parents[2] / "physics" / "py" / "tests" / "fixtures" / "openf1"


def circle(radius_m, n=120):
    return tuple(
        (radius_m * math.cos(2.0 * math.pi * i / n), radius_m * math.sin(2.0 * math.pi * i / n))
        for i in range(n)
    )


def stadium(radius_m=60.0, straight_m=400.0, step_m=10.0):
    """Two straights joined by two half circles, counter-clockwise, evenly spaced."""
    pts = []
    n_straight = round(straight_m / step_m)
    n_arc = round(math.pi * radius_m / step_m)
    for i in range(n_straight):
        pts.append((i * step_m, -radius_m))
    cx = (n_straight) * step_m
    for i in range(n_arc):
        a = -math.pi / 2 + math.pi * i / n_arc
        pts.append((cx + radius_m * math.cos(a), radius_m * math.sin(a)))
    for i in range(n_straight):
        pts.append((cx - i * step_m, radius_m))
    for i in range(n_arc):
        a = math.pi / 2 + math.pi * i / n_arc
        pts.append((radius_m * math.cos(a), radius_m * math.sin(a)))
    return tuple(pts)


def model(points, length_m):
    seg = TrackSegment(1, "Lap", "straight", 1, length_m, 0.0)
    return TrackModel("Test", (seg,), geometry_m=points)


def test_circle_outline_has_curvature_one_over_radius():
    curvature, length = outline_curvature(circle(80.0))
    assert length == pytest.approx(2.0 * math.pi * 80.0, rel=1e-3)
    assert all(k == pytest.approx(1.0 / 80.0, rel=2e-2) for k in curvature)


def test_clockwise_outline_has_negative_curvature():
    curvature, _ = outline_curvature(tuple(reversed(circle(80.0))))
    assert all(k < 0.0 for k in curvature)


def test_signed_curvature_integrates_to_one_full_turn():
    pts = stadium()
    curvature, length = outline_curvature(pts)
    assert sum(curvature) * length / len(curvature) == pytest.approx(2.0 * math.pi, rel=1e-9)


def test_straights_have_no_curvature_and_arcs_have_the_arc_curvature():
    pts = stadium(radius_m=60.0, straight_m=400.0)
    curvature, _ = outline_curvature(pts)
    assert abs(curvature[20]) < 1e-3  # middle of the first straight
    n_straight = 40
    arc_mid = n_straight + round(math.pi * 60.0 / 10.0) // 2
    assert curvature[arc_mid] == pytest.approx(1.0 / 60.0, rel=0.05)


def test_discretise_takes_curvature_from_the_outline_and_stretches_it_to_the_lap_length():
    pts = circle(80.0)
    outline_length = 2.0 * math.pi * 80.0
    track = model(pts, 1.02 * outline_length)  # official length 2 % longer than the outline
    grid = discretise(track, 5.0)
    assert all(k == pytest.approx(1.0 / (80.0 * 1.02), rel=3e-2) for k in grid.step_curvature)


def test_without_an_outline_the_segment_radii_are_used():
    seg = TrackSegment(1, "Loop", "corner", 1, 500.0, 100.0)
    grid = discretise(TrackModel("Loop", (seg,)), 5.0)
    assert all(k == pytest.approx(0.01) for k in grid.step_curvature)


def test_segments_still_give_the_sector_and_name_of_each_step_when_an_outline_exists():
    a = TrackSegment(1, "A", "straight", 1, 300.0, 0.0)
    b = TrackSegment(2, "B", "corner", 2, 200.0, 50.0)
    grid = discretise(TrackModel("T", (a, b), geometry_m=circle(80.0)), 10.0)
    assert grid.step_segment[0] == 0 and grid.step_segment[-1] == 1
    assert grid.step_sector[0] == 1 and grid.step_sector[-1] == 2


def test_the_demo_circuit_has_no_outline():
    assert load_track(SAMPLE_TRACK).geometry_m is None


@pytest.mark.parametrize("name", ["monza", "silverstone", "monaco"])
def test_fixture_tracks_load_with_their_outline(name):
    track = load_track(FIXTURES / f"{name}_track.json")
    assert track.geometry_m is not None and len(track.geometry_m) > 200
    curvature, length = outline_curvature(track.geometry_m)
    assert length == pytest.approx(track.length_m, rel=0.05)
    assert sum(abs(k) for k in curvature) * length / len(curvature) > 2.0 * math.pi
    assert 5.0 < 1.0 / max(abs(k) for k in curvature) < 100.0  # tightest corner radius


def test_loader_rejects_a_malformed_outline(tmp_path):
    doc = json.loads(SAMPLE_TRACK.read_text(encoding="utf-8"))
    doc["geometry"] = {"points": [[0.0, 0.0], [1.0, 2.0]]}
    path = tmp_path / "bad.json"
    path.write_text(json.dumps(doc), encoding="utf-8")
    with pytest.raises(ParamError, match="geometry"):
        load_track(path)
    doc["geometry"] = {"points": [[0.0, "x"]] * 10}
    path.write_text(json.dumps(doc), encoding="utf-8")
    with pytest.raises(ParamError, match="geometry"):
        load_track(path)


# ----------------------------------------------------------------- elevation


def hill(points, amplitude_m):
    """One smooth climb and descent per lap: height = A (1 - cos) / 2 of the way round."""
    n = len(points)
    return tuple(0.5 * amplitude_m * (1.0 - math.cos(2.0 * math.pi * i / n)) for i in range(n))


def test_grade_of_a_constant_climb_matches_the_slope_and_the_lap_sums_to_zero():
    pts = circle(100.0, n=200)
    heights = hill(pts, 10.0)
    grade = outline_grade(pts, heights)
    length = 2.0 * math.pi * 100.0
    # The steepest slope of a raised cosine is (A/2)(2 pi / L), and a Gaussian of
    # width sigma scales a sine of wavenumber k by exp(-(k sigma)^2 / 2).
    k = 2.0 * math.pi / length
    smoothing = math.exp(-0.5 * (k * ELEVATION_SMOOTHING_M) ** 2)
    assert max(grade) == pytest.approx(5.0 * k * smoothing, rel=0.03)
    assert min(grade) == pytest.approx(-max(grade), rel=0.03)
    assert sum(grade) == pytest.approx(0.0, abs=1e-9)


def test_flat_heights_give_zero_grade():
    pts = circle(100.0)
    assert all(g == 0.0 for g in outline_grade(pts, (3.0,) * len(pts)))


def test_discretise_carries_the_grade_and_flat_tracks_have_none():
    pts = circle(100.0, n=200)
    seg = TrackSegment(1, "Lap", "straight", 1, 2.0 * math.pi * 100.0, 0.0)
    grid = discretise(TrackModel("Hill", (seg,), pts, hill(pts, 10.0)), 5.0)
    assert len(grid.step_grade) == grid.n_steps and max(grid.step_grade) > 0.04
    assert discretise(TrackModel("Flat", (seg,), pts), 5.0).grade(3) == 0.0


def test_fixture_tracks_load_their_heights_and_climb_a_plausible_amount():
    for name, climb_m in (("monza", 12.4), ("silverstone", 11.2), ("monaco", 41.1)):
        track = load_track(FIXTURES / f"{name}_track.json")
        assert track.elevation_m is not None and len(track.elevation_m) == len(track.geometry_m)
        assert max(track.elevation_m) - min(track.elevation_m) == pytest.approx(climb_m, abs=0.2)
        grid = discretise(track, 5.0)
        assert 0.01 < max(grid.step_grade) < 0.15
        assert sum(grid.step_grade) * grid.ds_m == pytest.approx(0.0, abs=2.0)


def test_slope_force_is_the_weight_component_along_the_track(car, env, cal):
    case = make_case(lumped(car), env, cal, 30.0)
    weight = case.mass.total_kg * 9.80665
    assert slope_force(case, 0.0) == 0.0
    assert slope_force(case, 0.1) == pytest.approx(weight * 0.1 / math.sqrt(1.01))
    assert slope_force(case, -0.1) == pytest.approx(-slope_force(case, 0.1))


def test_climbing_slows_the_car_and_descending_speeds_it_up(car, env, cal):
    case = make_case(lumped(car), env, cal, 30.0)
    v = 60.0
    flat = max_acceleration(case, v, 0.0)
    assert max_acceleration(case, v, 0.0, 0.06) < flat < max_acceleration(case, v, 0.0, -0.06)
    # While the engine is the limit, the slope takes exactly its force off the drive.
    gear = powertrain.select_gear(case.car, v)
    m_eff = powertrain.effective_mass(case.car, case.mass.total_kg, gear)
    lost = (flat - max_acceleration(case, v, 0.0, 0.06)) * m_eff
    assert lost == pytest.approx(slope_force(case, 0.06))


def test_braking_is_stronger_uphill_than_downhill(car, env, cal):
    case = make_case(lumped(car), env, cal, 30.0)
    up, level, down = (max_deceleration(case, 60.0, 0.0, g) for g in (0.06, 0.0, -0.06))
    assert up > level > down
