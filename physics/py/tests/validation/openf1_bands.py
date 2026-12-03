"""OpenF1 sanity bands: fixture loaders, metric extraction and band checks.

Plan step 5b (Physics-Model-Core-Completion-Plan.md). The bands catch gross
errors against 2024 qualifying data; they are not a calibration (Track D).

Everything here reads only ``tests/fixtures/openf1``. Names follow the
database conventions: snake_case with the unit as the last word.
"""

from __future__ import annotations

import json
from dataclasses import dataclass
from datetime import datetime
from pathlib import Path

import numpy as np

FIXTURE_DIR = Path(__file__).resolve().parents[1] / "fixtures" / "openf1"
TRACK_NAMES = ("monza", "silverstone", "monaco")

STANDARD_GRAVITY_M_S2 = 9.80665
CLEAN_LAP_LIMIT = 1.07  # a clean lap is within 107 % of the fastest lap
MAX_SAMPLE_GAP_S = 0.5  # wider gaps are dropouts: no deceleration is read across them
TRACE_POINTS = 500

# Set to True when plan step 5 (solver on the new models) lands. Until then the
# comparisons between model and data are expected to fail and are marked xfail.
STEP_5_LANDED = False


# ------------------------------------------------------------------- bands


@dataclass(frozen=True)
class Band:
    """A sanity band, either relative to a data value or an absolute range."""

    name: str
    rel_tolerance: float | None = None  # model within +/- this fraction of the data value
    low: float | None = None  # absolute lower bound
    high: float | None = None  # absolute upper bound

    def check(self, model_value: float, data_value: float | None = None) -> bool:
        if self.rel_tolerance is not None:
            if data_value is None:
                raise ValueError(f"band {self.name!r} needs a data value")
            return abs(model_value - data_value) <= self.rel_tolerance * data_value
        if self.low is not None and model_value < self.low:
            return False
        if self.high is not None and model_value > self.high:
            return False
        return True


# Approved by J (plan section 3, step 5b, decision Q3). A failing band is
# investigated before it is widened, and every widening is noted here.
TOP_SPEED_BAND = Band("top_speed_kmh", rel_tolerance=0.08)
PEAK_BRAKING_BAND = Band("peak_braking_decel_g", low=3.5, high=6.5)
MIN_CORNER_SPEED_BAND = Band("min_corner_speed_kmh", rel_tolerance=0.12)
LAP_TIME_BAND = Band("lap_time_s", rel_tolerance=0.10)
TRACE_CORRELATION_MIN = 0.9
BRAKING_POINT_TOLERANCE_M = 40.0  # provisional; disabled until Track D (D2) reference traces


# ---------------------------------------------------------------- fixtures


def _read(track: str, kind: str):
    if track not in TRACK_NAMES:
        raise ValueError(f"unknown track {track!r}; expected one of {TRACK_NAMES}")
    path = FIXTURE_DIR / f"{track}_{kind}.json"
    with path.open(encoding="utf-8") as handle:
        return json.load(handle)


def load_session(track: str) -> dict:
    return _read(track, "session")[0]


def load_laps(track: str) -> list[dict]:
    return _read(track, "laps")


def load_car_data(track: str) -> list[dict]:
    return _read(track, "car_data")


def track_file(track: str) -> Path:
    """Path of the track file the solver reads (same format as sample_track.json)."""
    return FIXTURE_DIR / f"{track}_track.json"


def parse_time_s(stamp: str) -> float:
    """ISO 8601 timestamp to seconds since the epoch."""
    return datetime.fromisoformat(stamp).timestamp()


# -------------------------------------------------------------- lap choice


def clean_laps(laps: list[dict]) -> list[dict]:
    """Timed, non pit-out laps within 107 % of the fastest timed lap."""
    timed = [lap for lap in laps if lap.get("lap_duration") is not None]
    if not timed:
        return []
    limit = CLEAN_LAP_LIMIT * min(lap["lap_duration"] for lap in timed)
    return [
        lap
        for lap in timed
        if not lap.get("is_pit_out_lap") and lap["lap_duration"] <= limit
    ]


def fastest_clean_lap(laps: list[dict]) -> dict:
    clean = clean_laps(laps)
    if not clean:
        raise ValueError("no clean lap in the data")
    return min(clean, key=lambda lap: lap["lap_duration"])


def lap_time_spread_pct(laps: list[dict]) -> float:
    """Coefficient of variation of the clean lap times, in percent."""
    times = np.array([lap["lap_duration"] for lap in clean_laps(laps)], dtype=float)
    return float(times.std() / times.mean() * 100.0)


# ------------------------------------------------------------ speed trace


@dataclass(frozen=True)
class SpeedTrace:
    """One lap of car data: time, speed and the distance integrated from speed."""

    time_s: np.ndarray  # seconds since the first sample of the lap
    speed_kmh: np.ndarray
    distance_m: np.ndarray  # trapezoid integral of speed over time

    @property
    def length_m(self) -> float:
        return float(self.distance_m[-1])

    def at_lap_fraction(self, fraction: np.ndarray) -> np.ndarray:
        """Speed in km/h at each lap fraction (0 to 1), by linear interpolation."""
        return np.interp(fraction, self.distance_m / self.length_m, self.speed_kmh)


def lap_trace(car_data: list[dict], lap: dict) -> SpeedTrace:
    """Cut the car data to one lap and integrate speed into distance.

    ``car_data`` reaches a few seconds past each end of the lap, so only the
    samples between the lap start and start + ``lap_duration`` are kept.
    """
    start_s = parse_time_s(lap["date_start"])
    end_s = start_s + lap["lap_duration"]
    rows = [
        (parse_time_s(row["date"]), float(row["speed"]))
        for row in car_data
        if start_s <= parse_time_s(row["date"]) <= end_s
    ]
    if len(rows) < 3:
        raise ValueError("fewer than 3 car-data samples inside the lap")
    rows.sort()
    time_s = np.array([t for t, _ in rows]) - rows[0][0]
    speed_kmh = np.array([v for _, v in rows])
    speed_m_s = speed_kmh / 3.6
    step_m = 0.5 * (speed_m_s[1:] + speed_m_s[:-1]) * np.diff(time_s)
    distance_m = np.concatenate(([0.0], np.cumsum(step_m)))
    return SpeedTrace(time_s, speed_kmh, distance_m)


def fastest_lap_trace(track: str) -> SpeedTrace:
    return lap_trace(load_car_data(track), fastest_clean_lap(load_laps(track)))


# ------------------------------------------------------------- band metrics


def top_speed_kmh(speed_kmh: np.ndarray) -> float:
    return float(np.max(speed_kmh))


def min_corner_speed_kmh(speed_kmh: np.ndarray) -> float:
    """Slowest point of the lap. Sampling can read a few km/h high."""
    return float(np.min(speed_kmh))


def peak_braking_decel_g(time_s: np.ndarray, speed_kmh: np.ndarray) -> float:
    """Largest deceleration between consecutive samples, in g.

    Intervals wider than 0.5 s are dropouts and are skipped. Sampling at about
    4 Hz smooths the peak, so the value reads slightly low.
    """
    dt = np.diff(time_s)
    dv_m_s = np.diff(speed_kmh) / 3.6
    usable = (dt > 0.0) & (dt <= MAX_SAMPLE_GAP_S)
    if not usable.any():
        raise ValueError("no usable sample interval")
    decel = -dv_m_s[usable] / dt[usable] / STANDARD_GRAVITY_M_S2
    return float(max(decel.max(), 0.0))


def trace_correlation(
    a_fraction: np.ndarray,
    a_speed_kmh: np.ndarray,
    b_fraction: np.ndarray,
    b_speed_kmh: np.ndarray,
    points: int = TRACE_POINTS,
) -> float:
    """Pearson correlation of two speed traces on a common lap-fraction grid.

    Each trace is given against lap fraction (distance divided by lap length),
    so the result ignores scale and the small length difference between the
    integrated data and the track model.
    """
    grid = np.linspace(0.0, 1.0, points)
    a = np.interp(grid, a_fraction, a_speed_kmh)
    b = np.interp(grid, b_fraction, b_speed_kmh)
    if a.std() == 0.0 or b.std() == 0.0:
        raise ValueError("a constant trace has no correlation")
    return float(np.corrcoef(a, b)[0, 1])


@dataclass(frozen=True)
class DataBands:
    """The data side of every band for one circuit."""

    track: str
    top_speed_kmh: float
    peak_braking_decel_g: float
    min_corner_speed_kmh: float
    lap_time_s: float
    trace: SpeedTrace


def data_metrics(track: str) -> DataBands:
    lap = fastest_clean_lap(load_laps(track))
    trace = lap_trace(load_car_data(track), lap)
    return DataBands(
        track=track,
        top_speed_kmh=top_speed_kmh(trace.speed_kmh),
        peak_braking_decel_g=peak_braking_decel_g(trace.time_s, trace.speed_kmh),
        min_corner_speed_kmh=min_corner_speed_kmh(trace.speed_kmh),
        lap_time_s=float(lap["lap_duration"]),
        trace=trace,
    )


# ------------------------------------------------------------ model metrics


@dataclass(frozen=True)
class ModelBands:
    """The model side of every band for one solved lap."""

    top_speed_kmh: float
    peak_braking_decel_g: float
    min_corner_speed_kmh: float
    lap_time_s: float
    lap_fraction: np.ndarray
    speed_kmh: np.ndarray


def model_metrics(solution) -> ModelBands:
    """Band metrics from an ``apexphys.types.LapSolution``.

    Reads only ``distance_m``, ``speed_m_s``, ``a_x_m_s2``, ``brake`` and
    ``lap_time_s``, so it keeps working while the solver internals change.
    """
    distance_m = np.asarray(solution.distance_m, dtype=float)
    speed_kmh = np.asarray(solution.speed_m_s, dtype=float) * 3.6
    a_x = np.asarray(solution.a_x_m_s2, dtype=float)
    braking = np.asarray(solution.brake, dtype=float) > 0.0
    peak_decel_m_s2 = float(np.max(-a_x[braking])) if braking.any() else 0.0
    return ModelBands(
        top_speed_kmh=top_speed_kmh(speed_kmh),
        peak_braking_decel_g=peak_decel_m_s2 / STANDARD_GRAVITY_M_S2,
        min_corner_speed_kmh=min_corner_speed_kmh(speed_kmh),
        lap_time_s=float(solution.lap_time_s),
        lap_fraction=distance_m / distance_m[-1],
        speed_kmh=speed_kmh,
    )


def solve_track(track: str, car, env, cal, ds_m: float = 5.0) -> ModelBands:
    """Solve one flying lap of a fixture circuit with the current solver."""
    from dataclasses import replace

    from apexphys.params import default_solver_config, load_track
    from apexphys.solver import solve_lap

    config = replace(default_solver_config(), ds_m=ds_m, standing_start=False)
    solution = solve_lap(car, load_track(track_file(track)), env, cal, config)
    return model_metrics(solution)
