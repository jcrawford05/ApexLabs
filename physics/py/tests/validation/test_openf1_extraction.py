"""The OpenF1 metric extraction, checked against the cached fixtures.

These tests do not call the solver. They pin the numbers quoted in plan step 5b
so a change to the loaders or the extraction shows up here, not as a
mysterious band failure.
"""

import json
from types import SimpleNamespace

import numpy as np
import pytest

import openf1_bands as ob

# Plan step 5b statistics. Rounded in the plan, so compared at that rounding.
EXPECTED = {
    #              lap_s  clean  cv_pct top_kmh slow_kmh brake_g
    "monza":       (79.327, 87, 1.0, 347, 73, 5.7),
    "silverstone": (85.819, 80, 1.9, 325, 90, 5.7),
    "monaco":      (70.270, 143, 1.3, 288, 46, 4.3),
}
TRACKS = list(ob.TRACK_NAMES)


# ------------------------------------------------------------- fixtures


@pytest.mark.parametrize("track", TRACKS)
def test_fixture_files_load(track):
    session = ob.load_session(track)
    assert session["session_type"] == "Qualifying"
    assert session["year"] == 2024
    assert ob.load_laps(track)
    assert ob.load_car_data(track)
    assert ob.track_file(track).is_file()


def test_unknown_track_is_rejected():
    with pytest.raises(ValueError, match="unknown track"):
        ob.load_laps("spa")


@pytest.mark.parametrize("track", TRACKS)
def test_car_data_is_one_driver_sorted_in_time(track):
    rows = ob.load_car_data(track)
    assert len({row["driver_number"] for row in rows}) == 1
    times = [ob.parse_time_s(row["date"]) for row in rows]
    assert times == sorted(times)


# ------------------------------------------------------------ lap choice


@pytest.mark.parametrize("track", TRACKS)
def test_fastest_clean_lap_matches_the_plan(track):
    lap = ob.fastest_clean_lap(ob.load_laps(track))
    assert lap["lap_duration"] == pytest.approx(EXPECTED[track][0], abs=1e-9)
    assert not lap["is_pit_out_lap"]


@pytest.mark.parametrize("track", TRACKS)
def test_clean_lap_count_matches_the_plan(track):
    assert len(ob.clean_laps(ob.load_laps(track))) == EXPECTED[track][1]


@pytest.mark.parametrize("track", TRACKS)
def test_lap_time_spread_matches_the_plan(track):
    assert ob.lap_time_spread_pct(ob.load_laps(track)) == pytest.approx(
        EXPECTED[track][2], abs=0.05
    )


def test_clean_laps_drop_pit_out_untimed_and_slow_laps():
    laps = [
        {"lap_duration": 80.0, "is_pit_out_lap": False},
        {"lap_duration": 85.6, "is_pit_out_lap": False},  # exactly 107 %: kept
        {"lap_duration": 85.7, "is_pit_out_lap": False},  # over 107 %
        {"lap_duration": 79.0, "is_pit_out_lap": True},  # fastest but a pit-out lap
        {"lap_duration": None, "is_pit_out_lap": False},  # untimed
    ]
    # The 107 % limit is taken from the fastest timed lap, 79.0 s, even though
    # that lap is itself excluded: 79.0 * 1.07 = 84.53 s.
    assert [lap["lap_duration"] for lap in ob.clean_laps(laps)] == [80.0]
    assert ob.fastest_clean_lap(laps)["lap_duration"] == 80.0


def test_no_clean_lap_is_an_error():
    with pytest.raises(ValueError):
        ob.fastest_clean_lap([{"lap_duration": None, "is_pit_out_lap": True}])


# ------------------------------------------------------------ speed trace


@pytest.mark.parametrize("track", TRACKS)
def test_trace_covers_the_lap(track):
    trace = ob.fastest_lap_trace(track)
    lap_s = EXPECTED[track][0]
    assert trace.time_s[0] == pytest.approx(0.0)
    # Samples are about 0.24 s apart, with a few dropouts, so the cut lap is
    # within a second of the lap time.
    assert trace.time_s[-1] == pytest.approx(lap_s, abs=1.0)
    assert np.all(np.diff(trace.time_s) > 0.0)
    assert np.all(np.diff(trace.distance_m) >= 0.0)


@pytest.mark.parametrize("track", TRACKS)
def test_integrated_distance_is_near_the_track_length(track):
    with ob.track_file(track).open(encoding="utf-8") as handle:
        length_m = json.load(handle)["length_m"]
    trace = ob.fastest_lap_trace(track)
    assert trace.length_m == pytest.approx(length_m, rel=0.05)


def test_lap_fraction_lookup_spans_the_lap():
    trace = ob.fastest_lap_trace("monza")
    speed = trace.at_lap_fraction(np.array([0.0, 1.0]))
    assert speed[0] == trace.speed_kmh[0]
    assert speed[1] == trace.speed_kmh[-1]


def test_lap_trace_needs_samples():
    lap = {"date_start": "2024-01-01T00:00:00+00:00", "lap_duration": 60.0}
    with pytest.raises(ValueError):
        ob.lap_trace([], lap)


# ----------------------------------------------------------- band metrics


@pytest.mark.parametrize("track", TRACKS)
def test_data_metrics_match_the_plan(track):
    _, _, _, top_kmh, slow_kmh, brake_g = EXPECTED[track]
    data = ob.data_metrics(track)
    assert data.top_speed_kmh == top_kmh
    assert data.min_corner_speed_kmh == slow_kmh
    assert data.peak_braking_decel_g == pytest.approx(brake_g, abs=0.1)
    assert data.lap_time_s == pytest.approx(EXPECTED[track][0], abs=1e-9)


@pytest.mark.parametrize("track", TRACKS)
def test_data_peak_braking_is_inside_the_approved_band(track):
    # The 3.5 to 6.5 g band was set from these sampled peaks.
    assert ob.PEAK_BRAKING_BAND.check(ob.data_metrics(track).peak_braking_decel_g)


def test_peak_braking_from_a_known_ramp():
    # Constant 2 g after a flat start, sampled every 0.25 s.
    time_s = np.array([0.0, 0.25, 0.50, 0.75])
    drop_kmh = 2.0 * 9.80665 * 0.25 * 3.6
    speed_kmh = np.array([300.0, 300.0, 300.0 - drop_kmh, 300.0 - 2 * drop_kmh])
    assert ob.peak_braking_decel_g(time_s, speed_kmh) == pytest.approx(2.0)


def test_peak_braking_skips_dropouts():
    time_s = np.array([0.0, 0.25, 1.25])  # one second gap
    speed_kmh = np.array([300.0, 300.0, 100.0])
    assert ob.peak_braking_decel_g(time_s, speed_kmh) == 0.0


def test_peak_braking_is_zero_when_never_slowing():
    time_s = np.array([0.0, 0.25, 0.5])
    assert ob.peak_braking_decel_g(time_s, np.array([100.0, 120.0, 140.0])) == 0.0


def test_peak_braking_needs_a_usable_interval():
    with pytest.raises(ValueError):
        ob.peak_braking_decel_g(np.array([0.0, 2.0]), np.array([100.0, 90.0]))


# ------------------------------------------------------------ correlation


def test_correlation_ignores_scale_and_offset():
    x = np.linspace(0.0, 1.0, 200)
    speed = 200.0 + 100.0 * np.sin(6.0 * x)
    assert ob.trace_correlation(x, speed, x, 0.5 * speed + 20.0) == pytest.approx(1.0)


def test_correlation_ignores_sample_spacing():
    x1, x2 = np.linspace(0.0, 1.0, 150), np.linspace(0.0, 1.0, 410)
    shape = lambda x: 200.0 + 100.0 * np.sin(6.0 * x)
    assert ob.trace_correlation(x1, shape(x1), x2, shape(x2)) > 0.9999


def test_correlation_of_an_inverted_trace_is_negative():
    x = np.linspace(0.0, 1.0, 200)
    speed = 200.0 + 100.0 * np.sin(6.0 * x)
    assert ob.trace_correlation(x, speed, x, -speed) == pytest.approx(-1.0)


def test_correlation_rejects_a_constant_trace():
    x = np.linspace(0.0, 1.0, 10)
    with pytest.raises(ValueError):
        ob.trace_correlation(x, np.full(10, 250.0), x, np.arange(10.0))


@pytest.mark.parametrize("track", TRACKS)
def test_a_trace_correlates_perfectly_with_itself(track):
    trace = ob.fastest_lap_trace(track)
    fraction = trace.distance_m / trace.length_m
    assert ob.trace_correlation(fraction, trace.speed_kmh, fraction, trace.speed_kmh) == (
        pytest.approx(1.0)
    )


# ------------------------------------------------------------- band logic


def test_relative_band_edges():
    band = ob.Band("x", rel_tolerance=0.08)
    assert band.check(108.0, 100.0)
    assert band.check(92.0, 100.0)
    assert not band.check(108.1, 100.0)
    assert not band.check(91.9, 100.0)
    with pytest.raises(ValueError):
        band.check(100.0)


def test_absolute_band_edges():
    band = ob.PEAK_BRAKING_BAND
    assert band.check(3.5) and band.check(6.5)
    assert not band.check(3.49) and not band.check(6.51)


def test_approved_band_values():
    assert ob.TOP_SPEED_BAND.rel_tolerance == 0.08
    assert (ob.PEAK_BRAKING_BAND.low, ob.PEAK_BRAKING_BAND.high) == (3.5, 6.5)
    assert ob.MIN_CORNER_SPEED_BAND.rel_tolerance == 0.12
    assert ob.LAP_TIME_BAND.rel_tolerance == 0.10
    assert ob.TRACE_CORRELATION_MIN == 0.9


# ---------------------------------------------------------- model metrics


def fake_solution():
    # Three steps: accelerate, brake at 5 g, brake at 3 g (brake channel > 0).
    return SimpleNamespace(
        distance_m=(0.0, 100.0, 200.0, 300.0),
        speed_m_s=(50.0, 80.0, 40.0, 30.0),
        a_x_m_s2=(10.0, -5.0 * ob.STANDARD_GRAVITY_M_S2, -3.0 * ob.STANDARD_GRAVITY_M_S2),
        brake=(0.0, 1.0, 0.6),
        lap_time_s=77.7,
    )


def test_model_metrics_from_a_solution():
    m = ob.model_metrics(fake_solution())
    assert m.top_speed_kmh == pytest.approx(80.0 * 3.6)
    assert m.min_corner_speed_kmh == pytest.approx(30.0 * 3.6)
    assert m.peak_braking_decel_g == pytest.approx(5.0)
    assert m.lap_time_s == 77.7
    assert m.lap_fraction[0] == 0.0 and m.lap_fraction[-1] == 1.0


def test_model_peak_braking_ignores_decel_without_the_brakes():
    sol = fake_solution()
    sol.brake = (0.0, 0.0, 0.6)  # the 5 g step is drag on a lift-off, not braking
    assert ob.model_metrics(sol).peak_braking_decel_g == pytest.approx(3.0)
