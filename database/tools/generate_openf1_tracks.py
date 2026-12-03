#!/usr/bin/env python3
"""Build Apex Labs track files from real OpenF1 laps.

Pure Python, no dependencies. Run from anywhere:

    python3 database/tools/generate_openf1_tracks.py           # use the cache
    python3 database/tools/generate_openf1_tracks.py --refresh # download again

For each circuit it takes the 2024 qualifying pole lap from the OpenF1 API
(https://openf1.org): car position (x, y, z) and car data (speed, throttle,
brake, gear), about four samples a second. Responses are cached in
database/tools/openf1_cache/ so the files rebuild the same way offline.

From that lap it works out:
  * the track shape: a closed centre line resampled every few metres, with
    the length scaled to the official circuit length
  * segments: corners where the line turns tighter than CORNER_RADIUS_M,
    braking zones where the driver was on the brakes before a corner, and
    straights in between
  * each corner's radius (tightest smoothed radius) and direction
  * sectors, from the lap's official sector times
  * elevation at the start and end of every segment (OpenF1 z, metres)
  * the real lap as a reference: sector and segment times plus a speed trace

Writes database/data/tracks/<circuit>.json in the track file format
(database/data/sample_track.json) with these additions:
  segments[].direction          "left" / "right" (corners)
  segments[].elevation_start_m  metres above the circuit's lowest point
  segments[].elevation_end_m
  segments[].min_speed_kmh      slowest speed in the segment on the real lap
  geometry                      {"step_m", "points": [[x, y, z], ...]}; x/y in
                                metres with +y north (flip y to draw on screen)
  reference_lap                 the real lap the track was built from
"""

import argparse
import bisect
import json
import math
import os
import subprocess
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime, timedelta

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE_DIR = os.path.join(HERE, "openf1_cache")
OUT_DIR = os.path.normpath(os.path.join(HERE, "..", "data", "tracks"))
API = "https://api.openf1.org/v1/"

STEP_M = 5.0             # resampling step for the analysis
GEOMETRY_STEP_M = 10.0   # spacing of the stored map points
CORNER_RADIUS_M = 320.0  # tighter than this counts as a corner
MERGE_GAP_M = 25.0       # same-direction turning this close together is one corner
MIN_CORNER_TURN_DEG = 18.0
MIN_STRAIGHT_M = 20.0
MIN_BRAKING_M = 15.0

CIRCUITS = [
    {
        "file": "monza",
        "name": "Monza",
        "country": "Italy",
        "session": {"year": 2024, "circuit_short_name": "Monza",
                    "session_name": "Qualifying"},
        "length_m": 5793.0,
        # Detected corner number -> name. Chicanes are two or three corners.
        "corner_names": {
            1: "Rettifilo 1", 2: "Rettifilo 2", 3: "Roggia 1", 4: "Roggia 2",
            5: "Lesmo 1", 6: "Lesmo 2", 7: "Ascari 1", 8: "Ascari 2",
            9: "Ascari 3", 10: "Parabolica",
        },
    },
    {
        "file": "monaco",
        "name": "Monaco",
        "country": "Monaco",
        "session": {"year": 2024, "country_name": "Monaco",
                    "session_name": "Qualifying"},
        "length_m": 3337.0,
        "corner_names": {
            1: "Sainte Devote", 2: "Massenet", 3: "Casino", 4: "Mirabeau",
            5: "Grand Hotel Hairpin", 6: "Portier", 7: "Tunnel",
            8: "Nouvelle Chicane 1", 9: "Nouvelle Chicane 2", 10: "Tabac",
            11: "Swimming Pool 1", 12: "Swimming Pool 2", 13: "Rascasse",
        },
    },
    {
        "file": "silverstone",
        "name": "Silverstone",
        "country": "United Kingdom",
        "session": {"year": 2024, "circuit_short_name": "Silverstone",
                    "session_name": "Qualifying"},
        "length_m": 5891.0,
        "corner_names": {
            1: "Abbey", 2: "Farm", 3: "Village", 4: "The Loop", 5: "Brooklands",
            6: "Luffield", 7: "Woodcote", 8: "Copse", 9: "Maggotts 1",
            10: "Maggotts 2", 11: "Becketts", 12: "Chapel", 13: "Stowe",
            14: "Vale", 15: "Club",
        },
    },
]


# ---------------------------------------------------------------------------
# OpenF1 access (cached)

def fetch(endpoint, params, cache_name, refresh):
    path = os.path.join(CACHE_DIR, cache_name + ".json")
    if os.path.exists(path) and not refresh:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    query = "&".join(
        urllib.parse.quote(str(k), safe="<>") + "=" + urllib.parse.quote(str(v))
        for k, v in params.items())
    url = API + endpoint + "?" + query
    try:
        request = urllib.request.Request(
            url, headers={"User-Agent": "apex-labs-track-tool"})
        with urllib.request.urlopen(request, timeout=60) as response:
            body = response.read().decode("utf-8")
    except urllib.error.URLError:
        # Some Python installs (python.org on macOS) have no CA certificates;
        # curl uses the system's.
        body = subprocess.run(
            ["curl", "-sSf", "--max-time", "60", "-A", "apex-labs-track-tool", url],
            check=True, capture_output=True, text=True).stdout
    data = json.loads(body)
    if not isinstance(data, list) or not data:
        raise RuntimeError(f"OpenF1 returned no {endpoint} data for {params}")
    os.makedirs(CACHE_DIR, exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(data, f)
    return data


def stamp(text):
    return datetime.fromisoformat(text).timestamp()


def iso(seconds):
    return datetime.utcfromtimestamp(seconds).strftime("%Y-%m-%dT%H:%M:%S")


# ---------------------------------------------------------------------------
# Signal helpers (closed loops)

def smooth_loop(values, sigma_samples):
    """Gaussian smoothing of a periodic series."""
    if sigma_samples <= 0:
        return list(values)
    radius = int(math.ceil(sigma_samples * 3))
    weights = [math.exp(-0.5 * (k / sigma_samples) ** 2)
               for k in range(-radius, radius + 1)]
    total = sum(weights)
    n = len(values)
    return [sum(w * values[(i + k - radius) % n] for k, w in enumerate(weights))
            / total for i in range(n)]


def catmull_rom(p0, p1, p2, p3, u):
    u2, u3 = u * u, u * u * u
    return 0.5 * ((2 * p1) + (-p0 + p2) * u + (2 * p0 - 5 * p1 + 4 * p2 - p3) * u2
                  + (-p0 + 3 * p1 - 3 * p2 + p3) * u3)


class TimeCurve:
    """Position at any time, through the location samples."""

    def __init__(self, samples):  # [(t, x, y, z)]
        self.t = [s[0] for s in samples]
        self.p = [s[1:] for s in samples]

    def at(self, t):
        i = max(1, min(bisect.bisect_right(self.t, t) - 1, len(self.t) - 3))
        t1, t2 = self.t[i], self.t[i + 1]
        u = 0.0 if t2 == t1 else (t - t1) / (t2 - t1)
        return tuple(
            catmull_rom(self.p[i - 1][k], self.p[i][k], self.p[i + 1][k],
                        self.p[i + 2][k], u)
            for k in range(3))


def interp(xs, ys, x):
    i = bisect.bisect_right(xs, x) - 1
    if i < 0:
        return ys[0]
    if i >= len(xs) - 1:
        return ys[-1]
    u = (x - xs[i]) / (xs[i + 1] - xs[i]) if xs[i + 1] != xs[i] else 0.0
    return ys[i] + (ys[i + 1] - ys[i]) * u


# ---------------------------------------------------------------------------
# Building one circuit

def load_lap(circuit, refresh):
    key = circuit["file"]
    session = fetch("sessions", circuit["session"], key + "_session", refresh)[0]
    laps = fetch("laps", {"session_key": session["session_key"]},
                 key + "_laps", refresh)
    clean = [l for l in laps if l.get("lap_duration") and l.get("date_start")
             and not l.get("is_pit_out_lap")
             and all(l.get(f"duration_sector_{i}") for i in (1, 2, 3))]
    lap = min(clean, key=lambda l: l["lap_duration"])
    start = stamp(lap["date_start"])
    window = {
        "session_key": session["session_key"],
        "driver_number": lap["driver_number"],
        "date>": iso(start - 3),
        "date<": iso(start + lap["lap_duration"] + 3),
    }
    location = fetch("location", window, key + "_location", refresh)
    car = fetch("car_data", window, key + "_car_data", refresh)
    return session, lap, location, car


def build(circuit, refresh):
    session, lap, location, car = load_lap(circuit, refresh)
    t0 = stamp(lap["date_start"])
    duration = lap["lap_duration"]
    official = circuit["length_m"]

    # OpenF1 positions are in decimetres.
    loc = sorted((stamp(p["date"]) - t0, p["x"] / 10.0, p["y"] / 10.0,
                  p["z"] / 10.0) for p in location)
    curve = TimeCurve(loc)
    cd = sorted((stamp(p["date"]) - t0, p) for p in car)
    ct = [c[0] for c in cd]
    speed = [c[1]["speed"] / 3.6 for c in cd]

    # Distance travelled, from the speed trace, then scaled so the lap
    # matches the official circuit length.
    times = [0.0] + [t for t in ct if 0.0 < t < duration] + [duration]
    dist = [0.0]
    for a, b in zip(times, times[1:]):
        dist.append(dist[-1] + 0.5 * (interp(ct, speed, a) + interp(ct, speed, b)) * (b - a))
    scale = official / dist[-1]
    dist = [d * scale for d in dist]

    def time_at(s):
        return interp(dist, times, s)

    def s_at(t):
        return interp(times, dist, t)

    # Resample the centre line every STEP_M metres; spread the small gap
    # between where the lap starts and ends so the loop closes.
    n = int(round(official / STEP_M))
    step = official / n
    raw = [curve.at(time_at(i * step)) for i in range(n)]
    end = curve.at(duration)
    drift = [end[k] - raw[0][k] for k in range(3)]
    pts = [tuple(raw[i][k] - drift[k] * i / n for k in range(3)) for i in range(n)]
    xs = smooth_loop([p[0] for p in pts], 2.0)
    ys = smooth_loop([p[1] for p in pts], 2.0)
    zs = smooth_loop([p[2] for p in pts], 6.0)

    # Signed curvature (+ = left turn with +y north).
    heading = [math.atan2(ys[(i + 1) % n] - ys[i - 1], xs[(i + 1) % n] - xs[i - 1])
               for i in range(n)]
    curv = []
    for i in range(n):
        d = heading[(i + 1) % n] - heading[i - 1]
        d = (d + math.pi) % (2 * math.pi) - math.pi
        curv.append(d / (2 * step))
    curv = smooth_loop(curv, 3.0)

    # Turning regions -> corners. A change of direction (a chicane) starts a
    # new corner; same-direction turning with a short gap stays one corner.
    def sign(k):
        return 0 if abs(k) <= 1.0 / CORNER_RADIUS_M else (1 if k > 0 else -1)
    regions = []
    i = 0
    while i < n:
        d = sign(curv[i])
        if d:
            j = i
            while j < n and sign(curv[j]) == d:
                j += 1
            regions.append([i, j, d])
            i = j
        else:
            i += 1
    merged = []
    for r in regions:
        if merged and merged[-1][2] == r[2] and (r[0] - merged[-1][1]) * step < MERGE_GAP_M:
            merged[-1][1] = r[1]
        else:
            merged.append(r)
    corners = []
    for a, b, d in merged:
        if math.degrees(abs(sum(curv[a:b])) * step) < MIN_CORNER_TURN_DEG:
            continue
        peak = max(range(a, b), key=lambda k: abs(curv[k]))
        corners.append({
            "start": a * step, "end": b * step, "apex": peak * step,
            "radius": 1.0 / abs(curv[peak]),
            "direction": "left" if d > 0 else "right",
        })

    # Braking zones: brake-on intervals ending at (or just inside) a corner.
    brake_on = []
    on = None
    for t, c in cd:
        if not 0.0 <= t <= duration:
            continue
        if c["brake"] and on is None:
            on = t
        elif not c["brake"] and on is not None:
            brake_on.append((s_at(on), s_at(t)))
            on = None
    if on is not None:
        brake_on.append((s_at(on), official))

    segments = []
    cursor = 0.0
    for idx, c in enumerate(corners, start=1):
        # The driver brakes in a straight line and turns in as the brakes come
        # off, so the braking zone runs from brakes-on to brakes-off (or the
        # apex), and the corner starts there.
        braking = None
        for b0, b1 in brake_on:
            if b0 < c["apex"] and b1 > c["start"] - 60.0 and b0 >= cursor - 1.0:
                braking = max(b0, cursor)
                c["start"] = max(c["start"], min(b1, c["apex"]))
        if braking is not None and c["start"] - braking >= MIN_BRAKING_M:
            if braking - cursor >= MIN_STRAIGHT_M:
                segments.append(["straight", cursor, braking, None])
            elif segments:
                segments[-1][2] = braking
            else:
                braking = cursor
            segments.append(["braking", braking, c["start"], idx])
        elif c["start"] - cursor >= MIN_STRAIGHT_M:
            segments.append(["straight", cursor, c["start"], None])
        elif segments:
            segments[-1][2] = c["start"]
        segments.append(["corner", c["start"], c["end"], idx])
        cursor = c["end"]
    if official - cursor >= MIN_STRAIGHT_M:
        segments.append(["straight", cursor, official, None])
    else:
        segments[-1][2] = official

    # Sectors from the lap's own sector times.
    s1 = s_at(lap["duration_sector_1"])
    s2 = s_at(lap["duration_sector_1"] + lap["duration_sector_2"])

    zmin = min(zs)

    def elevation(s):
        i = int(round(s / step)) % n
        return round(zs[i] - zmin, 1)

    def min_speed(a, b):
        vals = [c[1]["speed"] for c in cd if a <= s_at(c[0]) <= b and 0 <= c[0] <= duration]
        if not vals:
            vals = [interp(ct, speed, time_at((a + b) / 2)) * 3.6]
        return round(min(vals))

    names = circuit.get("corner_names", {})
    if names and len(names) != len(corners):
        print(f"  note: {circuit['name']} has {len(corners)} corners but "
              f"{len(names)} names; check corner_names")

    def corner_name(i):
        return names.get(i, f"T{i}")

    out_segments = []
    straight_count = 0
    lengths = [round(b - a) for _, a, b, _ in segments]
    lengths[-1] += int(round(official)) - sum(lengths)
    def ci_next(seq):
        for kind, _, _, ci in segments[seq:]:
            if ci:
                return ci
        return None

    for seq, ((kind, a, b, ci), length) in enumerate(zip(segments, lengths), start=1):
        mid = (a + b) / 2
        seg = {
            "seq": seq,
            "type": kind,
            "sector": 1 if mid < s1 else (2 if mid < s2 else 3),
            "length_m": length,
        }
        if kind == "corner":
            c = corners[ci - 1]
            seg["name"] = corner_name(ci)
            seg["radius_m"] = round(c["radius"], 1)
            seg["direction"] = c["direction"]
        elif kind == "braking":
            seg["name"] = f"{corner_name(ci)} braking"
        else:
            straight_count += 1
            seg["name"] = ("Main straight" if seq == 1
                           else f"Run to {corner_name(ci_next(seq))}"
                           if ci_next(seq) else "Run to the line")
        seg["elevation_start_m"] = elevation(a)
        seg["elevation_end_m"] = elevation(b)
        seg["min_speed_kmh"] = min_speed(a, b)
        out_segments.append(seg)

    # Map points, relative to the circuit's lowest / south-west corner.
    every = max(1, int(round(GEOMETRY_STEP_M / step)))
    xmin, ymin = min(xs), min(ys)
    points = [[round(xs[i] - xmin, 1), round(ys[i] - ymin, 1), round(zs[i] - zmin, 1)]
              for i in range(0, n, every)]

    # The real lap: segment times and a speed trace by distance.
    bounds = [0.0]
    for length in lengths:
        bounds.append(bounds[-1] + length)
    section_times = [round(time_at(b) - time_at(a), 3) for a, b in zip(bounds, bounds[1:])]
    trace = []
    for t, c in cd:
        if 0.0 <= t <= duration:
            trace.append({
                "distance_m": round(s_at(t), 1),
                "speed_kmh": c["speed"],
                "throttle_pct": c["throttle"],
                "brake": 1 if c["brake"] else 0,
                "gear": c["n_gear"],
            })

    return {
        "schema_version": 1,
        "name": circuit["name"],
        "country": circuit["country"],
        "openf1_circuit_key": session["circuit_key"],
        "source": "openf1",
        "length_m": official,
        "segments": out_segments,
        "geometry": {"step_m": round(step * every, 3), "points": points},
        "reference_lap": {
            "source": (f"OpenF1 {session['year']} {session['country_name']} "
                       f"{session['session_name']}, fastest lap"),
            "session_key": session["session_key"],
            "driver_number": lap["driver_number"],
            "lap_number": lap["lap_number"],
            "lap_time_s": lap["lap_duration"],
            "sector_times_s": [lap["duration_sector_1"], lap["duration_sector_2"],
                               lap["duration_sector_3"]],
            "section_times_s": section_times,
            "telemetry": trace,
        },
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--refresh", action="store_true",
                        help="download from OpenF1 again instead of using the cache")
    args = parser.parse_args()
    os.makedirs(OUT_DIR, exist_ok=True)
    for circuit in CIRCUITS:
        track = build(circuit, args.refresh)
        path = os.path.join(OUT_DIR, circuit["file"] + ".json")
        with open(path, "w", encoding="utf-8") as f:
            json.dump(track, f, indent=1, ensure_ascii=False)
            f.write("\n")
        segs = track["segments"]
        corners = [s for s in segs if s["type"] == "corner"]
        rise = max(p[2] for p in track["geometry"]["points"])
        print(f"{track['name']:<12} {len(segs):>3} segments, {len(corners):>2} corners, "
              f"{rise:5.1f} m elevation range -> {os.path.relpath(path)}")


if __name__ == "__main__":
    main()
