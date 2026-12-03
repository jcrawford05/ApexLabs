"""OpenF1 sanity bands: the solved lap against 2024 qualifying data.

Plan step 5b. Each band is its own test, so a failure names the metric. The
bands guard against gross errors; they are not a calibration (Track D). A
failing band is investigated before it is widened, and every widening is noted
in ``openf1_bands.py`` next to the band.

The comparisons are marked xfail until plan step 5 (the solver on the new
models) lands. Then set ``STEP_5_LANDED = True`` in ``openf1_bands.py``.
"""

import pytest

import openf1_bands as ob

TRACKS = list(ob.TRACK_NAMES)

model_not_ready = pytest.mark.xfail(
    not ob.STEP_5_LANDED,
    reason="plan step 5 (solver on the new models) has not landed; bands are not yet expected to hold",
    strict=False,
)


@pytest.fixture(scope="module")
def data_bands():
    return {track: ob.data_metrics(track) for track in TRACKS}


@pytest.fixture(scope="module")
def model_bands(car, env, cal):
    return {track: ob.solve_track(track, car, env, cal) for track in TRACKS}


@model_not_ready
@pytest.mark.parametrize("track", TRACKS)
def test_top_speed_within_8_pct(track, data_bands, model_bands):
    model, data = model_bands[track].top_speed_kmh, data_bands[track].top_speed_kmh
    assert ob.TOP_SPEED_BAND.check(model, data), f"{track}: model {model:.0f} km/h, data {data:.0f} km/h"


@model_not_ready
@pytest.mark.parametrize("track", TRACKS)
def test_peak_braking_between_3_5_and_6_5_g(track, model_bands):
    model = model_bands[track].peak_braking_decel_g
    assert ob.PEAK_BRAKING_BAND.check(model), f"{track}: model {model:.2f} g"


@model_not_ready
@pytest.mark.parametrize("track", TRACKS)
def test_slowest_corner_within_12_pct(track, data_bands, model_bands):
    model = model_bands[track].min_corner_speed_kmh
    data = data_bands[track].min_corner_speed_kmh
    assert ob.MIN_CORNER_SPEED_BAND.check(model, data), (
        f"{track}: model {model:.0f} km/h, data {data:.0f} km/h"
    )


@model_not_ready
@pytest.mark.parametrize("track", TRACKS)
def test_lap_time_within_10_pct(track, data_bands, model_bands):
    model, data = model_bands[track].lap_time_s, data_bands[track].lap_time_s
    assert ob.LAP_TIME_BAND.check(model, data), f"{track}: model {model:.2f} s, data {data:.2f} s"


@model_not_ready
@pytest.mark.parametrize("track", TRACKS)
def test_speed_trace_correlation_at_least_0_9(track, data_bands, model_bands):
    trace, model = data_bands[track].trace, model_bands[track]
    r = ob.trace_correlation(
        trace.distance_m / trace.length_m, trace.speed_kmh, model.lap_fraction, model.speed_kmh
    )
    assert r >= ob.TRACE_CORRELATION_MIN, f"{track}: correlation {r:.3f}"


@pytest.mark.skip(
    reason="needs Track D reference traces (D2); car_data alone cannot locate braking points"
)
@pytest.mark.parametrize("track", TRACKS)
def test_braking_points_within_40_m(track):
    assert ob.BRAKING_POINT_TOLERANCE_M == 40.0  # provisional band, disabled until D2
