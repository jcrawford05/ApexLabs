"""Track discretisation: the lap becomes equal steps of length ds.

Each step has a curvature, a segment and a sector. The segments name the parts
of the lap and give the sectors. The curvature comes from the track's outline
when it has one (``TrackModel.geometry_m``, GPS points every 10 m or so), and
from the segments' constant corner radii otherwise.
"""

import math
from dataclasses import dataclass

from apexphys.types import TrackModel

# Gaussian smoothing of the outline before the curvature is taken. GPS points
# are good to a few metres, which at a 10 m spacing would make a straight look
# like a string of tiny corners; 15 m removes that and keeps the tightest
# corners (a 180 degree hairpin stays around 11 m radius).
OUTLINE_SMOOTHING_M = 15.0
# Heights are quantised to 0.1 m, so the slope needs a wider window: 40 m keeps
# a 10 % climb and flattens the quantisation.
ELEVATION_SMOOTHING_M = 40.0


@dataclass(frozen=True)
class TrackGrid:
    """A lap cut into ``n_steps`` equal steps. Step i runs from node i to node i + 1.

    The lap is closed: node ``n_steps`` is node 0.
    """

    ds_m: float
    step_curvature: tuple[float, ...]  # 1/m, 0 on straights and braking zones
    step_segment: tuple[int, ...]  # index into TrackModel.segments
    step_sector: tuple[int, ...]
    # Slope of each step, rise over run (positive uphill); zero without heights.
    step_grade: tuple[float, ...] = ()
    # Direction of travel of each step, radians from +x (east) towards +y
    # (north); empty without an outline. Used for the wind (conditions.py).
    step_heading_rad: tuple[float, ...] = ()

    def grade(self, step: int) -> float:
        return self.step_grade[step] if self.step_grade else 0.0

    @property
    def n_steps(self) -> int:
        return len(self.step_curvature)

    @property
    def length_m(self) -> float:
        return self.ds_m * self.n_steps

    def node_curvature(self, node: int) -> float:
        """The tighter of the two steps that meet at ``node``."""
        n = self.n_steps
        return max(self.step_curvature[(node - 1) % n], self.step_curvature[node % n])


def _resample_closed(
    points: tuple[tuple[float, float], ...], heights: tuple[float, ...] | None
) -> tuple[list[float], list[float], list[float] | None, float]:
    """Resample a closed outline to even spacing along its length (x, y, height, length)."""
    n = len(points)
    closed = list(points) + [points[0]]
    cumulative = [0.0]
    for (x0, y0), (x1, y1) in zip(closed, closed[1:]):
        cumulative.append(cumulative[-1] + math.hypot(x1 - x0, y1 - y0))
    total = cumulative[-1]
    h = total / n
    z_closed = None if heights is None else list(heights) + [heights[0]]

    xs, ys, zs, j = [], [], [], 0
    for i in range(n):
        s = h * i
        while cumulative[j + 1] < s:
            j += 1
        span = cumulative[j + 1] - cumulative[j]
        f = (s - cumulative[j]) / span if span > 0.0 else 0.0
        xs.append(closed[j][0] + f * (closed[j + 1][0] - closed[j][0]))
        ys.append(closed[j][1] + f * (closed[j + 1][1] - closed[j][1]))
        if z_closed is not None:
            zs.append(z_closed[j] + f * (z_closed[j + 1] - z_closed[j]))
    return xs, ys, (zs if z_closed is not None else None), total


def _smooth_closed(values: list[float], smoothing_m: float, step_m: float) -> list[float]:
    """Gaussian smoothing of a periodic sequence; ``smoothing_m`` is the standard deviation."""
    n = len(values)
    sigma = smoothing_m / step_m
    half = int(math.ceil(3.0 * sigma))
    weights = [math.exp(-0.5 * (k / sigma) ** 2) for k in range(-half, half + 1)]
    norm = sum(weights)
    return [
        sum(weights[k + half] * values[(i + k) % n] for k in range(-half, half + 1)) / norm
        for i in range(n)
    ]


def outline_heading(
    points: tuple[tuple[float, float], ...], smoothing_m: float = OUTLINE_SMOOTHING_M
) -> tuple[list[float], float]:
    """Direction of travel (radians from +x towards +y) of each step of a closed outline.

    Entry ``i`` is the heading from node ``i`` to node ``i + 1`` of the evenly
    resampled, smoothed outline. Returns the headings and the outline's length.
    """
    n = len(points)
    xs, ys, _, total = _resample_closed(points, None)
    h = total / n
    xs, ys = _smooth_closed(xs, smoothing_m, h), _smooth_closed(ys, smoothing_m, h)
    heading = [
        math.atan2(ys[(i + 1) % n] - ys[i], xs[(i + 1) % n] - xs[i]) for i in range(n)
    ]
    return heading, total


def outline_curvature(
    points: tuple[tuple[float, float], ...], smoothing_m: float = OUTLINE_SMOOTHING_M
) -> tuple[list[float], float]:
    """Curvature (1/m, signed, left positive) at evenly spaced nodes round a closed outline.

    Returns the curvatures and the outline's length in metres. The outline is
    resampled to even spacing along its length, smoothed with a Gaussian of
    standard deviation ``smoothing_m`` and the curvature is the heading change
    between consecutive steps over the step length, so the signed sum times the
    step is exactly one full turn for a simple closed lap.
    """
    n = len(points)
    heading, total = outline_heading(points, smoothing_m)
    h = total / n
    curvature = [
        ((heading[i] - heading[i - 1] + math.pi) % (2.0 * math.pi) - math.pi) / h
        for i in range(n)
    ]
    return curvature, total


def outline_grade(
    points: tuple[tuple[float, float], ...],
    heights_m: tuple[float, ...],
    smoothing_m: float = ELEVATION_SMOOTHING_M,
) -> list[float]:
    """Slope (rise over run, positive uphill) of each step of a closed outline.

    Entry ``i`` is the slope of the step from node ``i`` to node ``i + 1`` of
    the evenly resampled outline. The heights are smoothed first, because they
    come in steps of 0.1 m and a 10 m spacing would make a staircase of slopes.
    The lap returns to its start height, so the slopes sum to zero.
    """
    n = len(points)
    _, _, zs, total = _resample_closed(points, heights_m)
    h = total / n
    zs = _smooth_closed(zs, smoothing_m, h)
    return [(zs[(i + 1) % n] - zs[i]) / h for i in range(n)]


def _per_step(
    values: list[float], n_steps: int, ds: float, lap_length_m: float, offset_m: float = 0.0
) -> list[float]:
    """Linear interpolation of node values (evenly spaced round the lap) at step midpoints.

    ``offset_m`` shifts the sample points along the lap (values that belong to
    the midpoints of the outline's steps, not its nodes, use minus half a step).
    """
    n = len(values)
    scale = n / lap_length_m  # the outline's own length differs a little from the lap's
    out = []
    for step in range(n_steps):
        position = ((step + 0.5) * ds + offset_m) * scale
        i = math.floor(position)
        f = position - i
        a, b = values[i % n], values[(i + 1) % n]
        out.append(a + f * (b - a))
    return out


def discretise(track: TrackModel, ds_m: float) -> TrackGrid:
    """Cut the lap into steps as close to ``ds_m`` as divides the lap length exactly.

    Each step takes the curvature, segment and sector of the segment its
    midpoint lies in, so segment boundaries land on nodes whenever the segment
    lengths are multiples of the step.
    """
    if ds_m <= 0.0:
        raise ValueError("ds_m must be positive")
    length = track.length_m
    n_steps = max(1, round(length / ds_m))
    ds = length / n_steps

    curvature, segment, sector = [], [], []
    index, segment_end = 0, track.segments[0].length_m
    for step in range(n_steps):
        midpoint = (step + 0.5) * ds
        while midpoint >= segment_end and index < len(track.segments) - 1:
            index += 1
            segment_end += track.segments[index].length_m
        seg = track.segments[index]
        curvature.append(seg.curvature_per_m)
        segment.append(index)
        sector.append(seg.sector)
    grade: list[float] = []
    heading: list[float] = []
    if track.geometry_m is not None:
        node_curvature, _ = outline_curvature(track.geometry_m)
        curvature = [abs(k) for k in _per_step(node_curvature, n_steps, ds, length)]
        if track.elevation_m is not None:
            node_grade = outline_grade(track.geometry_m, track.elevation_m)
            grade = _per_step(node_grade, n_steps, ds, length)
        # The outline headings belong to its steps, whose midpoints sit half a
        # step after its nodes; interpolate the direction as a unit vector so
        # the wrap at +-pi does no harm.
        outline_steps, _ = outline_heading(track.geometry_m)
        half = 0.5 * length / len(outline_steps)
        cos_h = _per_step([math.cos(a) for a in outline_steps], n_steps, ds, length, -half)
        sin_h = _per_step([math.sin(a) for a in outline_steps], n_steps, ds, length, -half)
        heading = [math.atan2(s, c) for s, c in zip(sin_h, cos_h)]
    return TrackGrid(
        ds, tuple(curvature), tuple(segment), tuple(sector), tuple(grade), tuple(heading)
    )
