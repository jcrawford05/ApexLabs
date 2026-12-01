#!/usr/bin/env python3
"""Generate the Apex Labs formula car preview model (binary glTF).

Pure Python, no dependencies. Run from anywhere:

    python3 desktop/tools/generate_formula_car.py

Writes desktop/assets/vehicles/formula_car/apex_formula_car.glb.

Coordinate system (matches Viewport3D): +Y up, +Z toward the nose, +X to the
car's left when viewed from behind... in practice: X is lateral, metres.
Ground is y = 0. Front axle z = +1.8, rear axle z = -1.8 (3.6 m wheelbase).
Dimensions follow the 2022+ ground-effect regulations: 5.6 m long, 2.0 m wide,
18" wheels with 720 mm tyres.

Node naming contract with desktop/src/viewport3d.cpp:
  world                       scene root; its direct children are "body" parts
                              that follow ride height (rake + heave).
  *Wheel / *Hub               wheel assembly: stays planted on the ground.
  *TireBand                   tyre compound sidewall band, tinted at runtime.
  *Link                       suspension member. Node origin = wheel-side end,
                              local +Z column = vector to the chassis-side end.
                              The viewer re-aims it so it stays attached.
  FrontWingPivot*             hinge for front wing flaps (each child rotates
                              about its pivot's local X axis).
  RearWingPivot               hinge for the rear wing elements.
  Nose, Diffuser, FrontLeftWheel   camera focus targets.
"""

import json
import math
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
OUT_PATH = os.path.normpath(
    os.path.join(HERE, "..", "assets", "vehicles", "formula_car",
                 "apex_formula_car.glb"))

# --------------------------------------------------------------------------
# Car layout constants
# --------------------------------------------------------------------------
FRONT_AXLE_Z = 1.80
REAR_AXLE_Z = -1.80
TYRE_RADIUS = 0.36
RIM_RADIUS = 0.235
FRONT_TYRE_WIDTH = 0.305
REAR_TYRE_WIDTH = 0.405
FRONT_TRACK_HALF = 0.80   # wheel centre x
REAR_TRACK_HALF = 0.775

# Rest ride heights (must match Viewport3D rest_front/rear_ride_mm_).
FRONT_RIDE_M = 0.031
REAR_RIDE_M = 0.078


# Tessellation multiplier for curved surfaces.
DETAIL = 1.5
# Faces meeting at more than this angle keep a hard edge; smaller angles are
# smoothed with shared vertex normals.
CREASE_DEG = 38.0


def rake(z):
    """Ride-height offset of the body's reference plane at station z."""
    t = (FRONT_AXLE_Z - z) / (FRONT_AXLE_Z - REAR_AXLE_Z)
    return FRONT_RIDE_M + (REAR_RIDE_M - FRONT_RIDE_M) * t


# --------------------------------------------------------------------------
# Materials (sRGB-ish base colours; the viewer applies its own flat lighting)
# --------------------------------------------------------------------------
MATERIALS = {
    "livery_red": (0.88, 0.03, 0.00),
    "livery_white": (0.93, 0.93, 0.94),
    "carbon": (0.15, 0.16, 0.18),
    "carbon_dark": (0.09, 0.10, 0.11),
    "cockpit": (0.035, 0.035, 0.04),
    "rubber": (0.10, 0.10, 0.11),
    "rim": (0.24, 0.25, 0.27),
    "metal": (0.55, 0.57, 0.60),
    "band": (1.0, 1.0, 1.0),   # tinted at runtime (grayscale lit)
    "helmet": (0.95, 0.85, 0.10),
    "visor": (0.06, 0.08, 0.12),
    "rain_light": (1.00, 0.12, 0.10),
}
MATERIAL_ORDER = list(MATERIALS.keys())


# --------------------------------------------------------------------------
# Vector helpers
# --------------------------------------------------------------------------
def add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def scale(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def length(a):
    return math.sqrt(dot(a, a))


def normalize(a):
    n = length(a)
    return (a[0] / n, a[1] / n, a[2] / n) if n > 1e-12 else (0.0, 0.0, 0.0)


def lerp(a, b, t):
    return a + (b - a) * t


def catmull(p0, p1, p2, p3, t):
    t2 = t * t
    t3 = t2 * t
    return 0.5 * ((2 * p1) + (-p0 + p2) * t +
                  (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 +
                  (-p0 + 3 * p1 - 3 * p2 + p3) * t3)


def spline_keys(keys, per_segment):
    """Smoothly resample a list of parameter tuples (Catmull-Rom)."""
    out = []
    n = len(keys)
    for i in range(n - 1):
        k0 = keys[max(i - 1, 0)]
        k1 = keys[i]
        k2 = keys[i + 1]
        k3 = keys[min(i + 2, n - 1)]
        for s in range(per_segment):
            t = s / per_segment
            out.append(tuple(catmull(k0[j], k1[j], k2[j], k3[j], t)
                             for j in range(len(k1))))
    out.append(tuple(keys[-1]))
    return out


# --------------------------------------------------------------------------
# Triangulation
# --------------------------------------------------------------------------
def ear_clip(poly2d):
    """Triangulate a simple polygon. Returns index triples."""
    n = len(poly2d)
    if n < 3:
        return []
    area = 0.0
    for i in range(n):
        x0, y0 = poly2d[i]
        x1, y1 = poly2d[(i + 1) % n]
        area += x0 * y1 - x1 * y0
    idx = list(range(n)) if area > 0 else list(range(n))[::-1]

    def is_convex(a, b, c):
        return ((b[0] - a[0]) * (c[1] - a[1]) -
                (b[1] - a[1]) * (c[0] - a[0])) > 1e-12

    def inside(p, a, b, c):
        d1 = (p[0] - b[0]) * (a[1] - b[1]) - (a[0] - b[0]) * (p[1] - b[1])
        d2 = (p[0] - c[0]) * (b[1] - c[1]) - (b[0] - c[0]) * (p[1] - c[1])
        d3 = (p[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (p[1] - a[1])
        neg = d1 < 0 or d2 < 0 or d3 < 0
        pos = d1 > 0 or d2 > 0 or d3 > 0
        return not (neg and pos)

    tris = []
    guard = 0
    while len(idx) > 3 and guard < 10000:
        guard += 1
        m = len(idx)
        clipped = False
        for i in range(m):
            ia, ib, ic = idx[(i - 1) % m], idx[i], idx[(i + 1) % m]
            a, b, c = poly2d[ia], poly2d[ib], poly2d[ic]
            if not is_convex(a, b, c):
                continue
            if any(inside(poly2d[j], a, b, c)
                   for j in idx if j not in (ia, ib, ic)):
                continue
            tris.append((ia, ib, ic))
            del idx[i]
            clipped = True
            break
        if not clipped:
            break
    if len(idx) == 3:
        tris.append(tuple(idx))
    elif len(idx) > 3:  # degenerate fallback: fan
        for i in range(1, len(idx) - 1):
            tris.append((idx[0], idx[i], idx[i + 1]))
    return tris


def cap_ring(ring):
    """Triangulate a planar-ish 3D ring by projecting on its Newell normal."""
    nx = ny = nz = 0.0
    m = len(ring)
    for i in range(m):
        a = ring[i]
        b = ring[(i + 1) % m]
        nx += (a[1] - b[1]) * (a[2] + b[2])
        ny += (a[2] - b[2]) * (a[0] + b[0])
        nz += (a[0] - b[0]) * (a[1] + b[1])
    ax, ay, az = abs(nx), abs(ny), abs(nz)
    if ax >= ay and ax >= az:
        pts = [(p[1], p[2]) for p in ring]
    elif ay >= az:
        pts = [(p[2], p[0]) for p in ring]
    else:
        pts = [(p[0], p[1]) for p in ring]
    return ear_clip(pts)


# --------------------------------------------------------------------------
# Mesh container
# --------------------------------------------------------------------------
class Mesh:
    def __init__(self):
        self.verts = []
        self.tris = []   # (i0, i1, i2, material)

    def add_vertex(self, p):
        self.verts.append(p)
        return len(self.verts) - 1

    def add_tri(self, a, b, c, material):
        self.tris.append((a, b, c, material))

    def merge(self, other):
        base = len(self.verts)
        self.verts.extend(other.verts)
        for a, b, c, mat in other.tris:
            self.tris.append((a + base, b + base, c + base, mat))
        return self

    def transformed(self, fn):
        out = Mesh()
        out.verts = [fn(v) for v in self.verts]
        out.tris = list(self.tris)
        return out

    def recolor(self, predicate, material):
        """Re-assign triangles whose centroid satisfies predicate."""
        new = []
        for a, b, c, mat in self.tris:
            pa, pb, pc = self.verts[a], self.verts[b], self.verts[c]
            centroid = ((pa[0] + pb[0] + pc[0]) / 3,
                        (pa[1] + pb[1] + pc[1]) / 3,
                        (pa[2] + pb[2] + pc[2]) / 3)
            new.append((a, b, c, material if predicate(centroid) else mat))
        self.tris = new
        return self

    def bounds_center(self):
        lo = [min(v[i] for v in self.verts) for i in range(3)]
        hi = [max(v[i] for v in self.verts) for i in range(3)]
        return tuple(0.5 * (lo[i] + hi[i]) for i in range(3))


def loft(rings, material, cap_start=True, cap_end=True, closed=True):
    """Skin consecutive rings (equal point counts) into a surface."""
    mesh = Mesh()
    n = len(rings[0])
    ids = [[mesh.add_vertex(p) for p in ring] for ring in rings]
    seg = n if closed else n - 1
    for r in range(len(rings) - 1):
        for j in range(seg):
            j2 = (j + 1) % n
            a, b = ids[r][j], ids[r][j2]
            c, d = ids[r + 1][j2], ids[r + 1][j]
            mat = material(j) if callable(material) else material
            mesh.add_tri(a, b, c, mat)
            mesh.add_tri(a, c, d, mat)
    if closed:
        for which, enabled in ((0, cap_start), (-1, cap_end)):
            if not enabled:
                continue
            ring = rings[which]
            cap_mat = material(-1) if callable(material) else material
            for t in cap_ring(ring):
                mesh.add_tri(ids[which][t[0]], ids[which][t[1]],
                             ids[which][t[2]], cap_mat)
    return mesh


# --------------------------------------------------------------------------
# Cross sections
# --------------------------------------------------------------------------
def body_section(z, xc, half_w, y_bot, y_top, exp=2.6, top_ratio=1.0,
                 bot_ratio=1.0, mid=0.45, segs=32):
    """Super-ellipse section in the XY plane at station z.

    top_ratio / bot_ratio narrow the section towards its top / bottom
    (teardrop engine covers, sidepod undercuts)."""
    ring = []
    y_mid = lerp(y_bot, y_top, mid)
    e = 2.0 / exp
    for i in range(segs):
        t = 2 * math.pi * i / segs
        c, s = math.cos(t), math.sin(t)
        x = math.copysign(abs(c) ** e, c)
        if s >= 0:
            y = y_mid + (y_top - y_mid) * (abs(s) ** e)
            x *= lerp(1.0, top_ratio, abs(s))
        else:
            y = y_mid - (y_mid - y_bot) * (abs(s) ** e)
            x *= lerp(1.0, bot_ratio, abs(s))
        ring.append((xc + half_w * x, y, z))
    return ring


def body_loft(keys, material, per_segment=6, segs=32, lower=None,
              lower_frac=0.35, spine=None, spine_frac=0.10):
    per_segment = max(1, round(per_segment * DETAIL))
    segs = int(round(segs * DETAIL / 4.0)) * 4
    """keys: (z, xc, half_w, y_bot, y_top, exp, top_ratio, bot_ratio).

    `lower` paints the underside band (sin(angle) < -lower_frac) and `spine`
    a thin stripe along the top centre; both follow section lines so the
    livery edges stay clean."""
    rings = []
    for k in spline_keys(keys, per_segment):
        z, xc, hw, yb, yt, ex, tr, br = k
        rings.append(body_section(z, xc, hw, yb, yt, ex, tr, br, segs=segs))

    def paint(j):
        if j < 0:
            return material
        t = 2 * math.pi * (j + 0.5) / segs
        if lower and math.sin(t) < -lower_frac:
            return lower
        if spine and math.sin(t) > 0 and abs(math.cos(t)) < spine_frac:
            return spine
        return material
    return loft(rings, paint)


def airfoil(n=22, thickness=0.10, camber=0.06, camber_pos=0.45):
    """Inverted cambered aerofoil (suction side down). Returns (s, t) loop
    with s along chord from 0 (LE) to 1 (TE)."""
    upper, lower = [], []
    for i in range(n + 1):
        beta = math.pi * i / n
        s = 0.5 * (1 - math.cos(beta))
        yt = 5 * thickness * (0.2969 * math.sqrt(s) - 0.1260 * s -
                              0.3516 * s * s + 0.2843 * s ** 3 -
                              0.1036 * s ** 4)
        if s < camber_pos:
            yc = camber / camber_pos ** 2 * (2 * camber_pos * s - s * s)
        else:
            yc = camber / (1 - camber_pos) ** 2 * (
                (1 - 2 * camber_pos) + 2 * camber_pos * s - s * s)
        yc = -yc  # inverted wing
        upper.append((s, yc + yt))
        lower.append((s, yc - yt))
    loop = upper[::-1] + lower[1:-1]
    return loop


def wing_section(x, le_z, le_y, chord, angle_deg, profile):
    a = math.radians(angle_deg)
    dz, dy = -math.cos(a), math.sin(a)       # chord direction (rearward)
    nz, ny = math.sin(a), math.cos(a)        # section "up"
    return [(x, le_y + chord * (s * dy + t * ny),
             le_z + chord * (s * dz + t * nz)) for s, t in profile]


def wing(stations, material, profile=None):
    """stations: list of (x, le_z, le_y, chord, angle_deg) from one tip to
    the other."""
    profile = profile or airfoil()
    rings = [wing_section(*st, profile) for st in stations]
    return loft(rings, material)


def plate(profile_zy, x0, x1, material):
    """Extrude a (z, y) side profile between x0 and x1 (endplates, fins)."""
    a = [(x0, y, z) for z, y in profile_zy]
    b = [(x1, y, z) for z, y in profile_zy]
    return loft([a, b], material)


def revolve(profile, center, side, material, segs=48, closed=True):
    segs = int(round(segs * DETAIL))
    """Revolve (r, a) profile around the X axis through center.

    a is the axial offset, positive = outboard (side = +1 for x > 0)."""
    rings = []
    for r, a in profile:
        ring = []
        for i in range(segs):
            t = 2 * math.pi * i / segs
            ring.append((center[0] + side * a,
                         center[1] + r * math.cos(t),
                         center[2] + r * math.sin(t)))
        rings.append(ring)
    if closed:
        rings.append(rings[0])
    return loft(rings, material, cap_start=not closed, cap_end=not closed)


def tube(points, rx, ry, material, segs=12, up=(0.0, 1.0, 0.0)):
    """Sweep an ellipse along a polyline. rx lies in the plane of `up`."""
    segs = int(round(segs * DETAIL))
    rings = []
    n = len(points)
    for i, p in enumerate(points):
        if i == 0:
            tangent = sub(points[1], points[0])
        elif i == n - 1:
            tangent = sub(points[-1], points[-2])
        else:
            tangent = sub(points[i + 1], points[i - 1])
        tangent = normalize(tangent)
        side = cross(up, tangent)
        if length(side) < 1e-6:
            side = cross((1.0, 0.0, 0.0), tangent)
        side = normalize(side)
        nrm = normalize(cross(tangent, side))
        ring = []
        for k in range(segs):
            t = 2 * math.pi * k / segs
            off = add(scale(side, rx * math.cos(t)),
                      scale(nrm, ry * math.sin(t)))
            ring.append(add(p, off))
        rings.append(ring)
    return loft(rings, material)


def ellipsoid(center, rx, ry, rz, material, rings=22, segs=40):
    out = []
    for i in range(1, rings):
        phi = math.pi * i / rings
        ring = []
        for k in range(segs):
            t = 2 * math.pi * k / segs
            ring.append((center[0] + rx * math.sin(phi) * math.cos(t),
                         center[1] + ry * math.cos(phi),
                         center[2] + rz * math.sin(phi) * math.sin(t)))
        out.append(ring)
    mesh = loft(out, material)
    return mesh


def smooth_path(points, per_segment=6):
    per_segment = max(1, round(per_segment * DETAIL))
    return [tuple(p) for p in spline_keys(points, per_segment)]


# --------------------------------------------------------------------------
# Scene graph
# --------------------------------------------------------------------------
class Node:
    def __init__(self, name, mesh=None, matrix=None, children=None):
        self.name = name
        self.mesh = mesh
        self.matrix = matrix
        self.children = children or []


def translation(t):
    return [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, t[0], t[1], t[2], 1]


def part(name, mesh, origin=None):
    """Node whose origin is `origin` (default: mesh bounds centre) and whose
    mesh is re-expressed relative to it."""
    origin = origin or mesh.bounds_center()
    local = mesh.transformed(lambda v: sub(v, origin))
    return Node(name, local, translation(origin))


def raked(mesh):
    return mesh.transformed(lambda v: (v[0], v[1] + rake(v[2]), v[2]))


def mirror_x(mesh):
    return mesh.transformed(lambda v: (-v[0], v[1], v[2]))


def both_sides(mesh):
    return Mesh().merge(mesh).merge(mirror_x(mesh))


# --------------------------------------------------------------------------
# Car parts (designed with the floor reference plane at y = 0; `raked`
# lifts them onto their ride height)
# --------------------------------------------------------------------------
def build_nose():
    keys = [
        # z,    xc,  hw,   ybot, ytop, exp, top, bot
        (2.76, 0.0, 0.050, 0.150, 0.215, 2.4, 0.80, 0.9),
        (2.62, 0.0, 0.085, 0.140, 0.270, 2.6, 0.75, 0.9),
        (2.40, 0.0, 0.125, 0.140, 0.360, 2.8, 0.70, 0.9),
        (2.10, 0.0, 0.165, 0.150, 0.470, 3.0, 0.70, 0.9),
        (1.80, 0.0, 0.205, 0.160, 0.570, 3.2, 0.72, 0.9),
        (1.55, 0.0, 0.240, 0.160, 0.625, 3.4, 0.75, 0.9),
    ]
    mesh = body_loft(keys, "livery_red", per_segment=5, lower="carbon",
                     lower_frac=0.2)
    # White nose tip.
    mesh.recolor(lambda c: c[2] > 2.55, "livery_white")
    return mesh


def build_chassis():
    keys = [
        (1.60, 0.0, 0.235, 0.160, 0.620, 3.4, 0.75, 0.90),
        (1.20, 0.0, 0.285, 0.140, 0.660, 3.6, 0.78, 0.85),
        (0.85, 0.0, 0.330, 0.120, 0.665, 3.8, 0.82, 0.80),
        (0.40, 0.0, 0.390, 0.100, 0.640, 4.0, 0.88, 0.80),
        (0.00, 0.0, 0.400, 0.100, 0.640, 4.0, 0.90, 0.80),
        (-0.20, 0.0, 0.380, 0.100, 0.640, 4.0, 0.90, 0.80),
    ]
    mesh = body_loft(keys, "livery_red", per_segment=5, lower="carbon",
                     lower_frac=0.2)
    # Cockpit opening: a dark tub set into the top of the monocoque.
    tub_keys = [
        (0.86, 0.0, 0.10, 0.62, 0.672, 3.0, 1.0, 1.0),
        (0.70, 0.0, 0.20, 0.62, 0.676, 3.5, 1.0, 1.0),
        (0.35, 0.0, 0.24, 0.62, 0.660, 4.0, 1.0, 1.0),
        (0.05, 0.0, 0.23, 0.62, 0.660, 4.0, 1.0, 1.0),
    ]
    mesh.merge(body_loft(tub_keys, "cockpit", per_segment=4, segs=24))
    return mesh


def build_engine_cover():
    keys = [
        (0.10, 0.0, 0.380, 0.100, 0.640, 4.0, 0.80, 0.80),
        (-0.10, 0.0, 0.370, 0.100, 0.780, 3.2, 0.45, 0.80),
        (-0.40, 0.0, 0.340, 0.100, 0.760, 3.0, 0.42, 0.80),
        (-0.80, 0.0, 0.300, 0.100, 0.680, 2.8, 0.45, 0.80),
        (-1.25, 0.0, 0.230, 0.105, 0.580, 2.6, 0.55, 0.80),
        (-1.70, 0.0, 0.150, 0.120, 0.480, 2.4, 0.65, 0.85),
        (-2.05, 0.0, 0.095, 0.160, 0.410, 2.2, 0.75, 0.90),
        (-2.22, 0.0, 0.060, 0.200, 0.370, 2.0, 0.85, 0.90),
    ]
    mesh = body_loft(keys, "livery_red", per_segment=6, segs=40,
                     lower="carbon", lower_frac=0.2,
                     spine="livery_white", spine_frac=0.08)
    return mesh


def build_roll_hoop():
    keys = [
        (0.10, 0.0, 0.110, 0.60, 0.940, 2.4, 0.35, 1.0),
        (0.02, 0.0, 0.130, 0.60, 0.985, 2.4, 0.35, 1.0),
        (-0.15, 0.0, 0.120, 0.60, 0.960, 2.4, 0.40, 1.0),
        (-0.45, 0.0, 0.090, 0.60, 0.800, 2.4, 0.50, 1.0),
    ]
    mesh = body_loft(keys, "livery_red", per_segment=5, segs=28)
    mesh.recolor(lambda c: c[1] > 0.93, "carbon")
    intake_keys = [
        (0.112, 0.0, 0.060, 0.810, 0.925, 2.2, 0.70, 1.0),
        (0.118, 0.0, 0.058, 0.812, 0.922, 2.2, 0.70, 1.0),
    ]
    mesh.merge(body_loft(intake_keys, "cockpit", per_segment=1, segs=24))
    # Onboard camera ("T-cam") on top of the airbox.
    mesh.merge(tube([(0.0, 1.0, 0.06), (0.0, 1.0, -0.06)], 0.045, 0.018,
                    "carbon_dark", segs=12))
    return mesh


def build_engine_fin():
    profile = [(-0.20, 0.90), (-0.30, 0.92), (-1.55, 0.62), (-1.60, 0.55),
               (-0.25, 0.75)]
    return plate(profile, -0.006, 0.006, "livery_white")


def build_sidepod():
    """Left sidepod (x < 0). Mirrored for the right."""
    keys = [
        (0.72, -0.545, 0.180, 0.240, 0.560, 3.0, 0.92, 0.65),
        (0.55, -0.565, 0.235, 0.190, 0.600, 3.2, 0.92, 0.55),
        (0.10, -0.560, 0.250, 0.160, 0.605, 3.4, 0.88, 0.45),
        (-0.45, -0.510, 0.210, 0.140, 0.560, 3.0, 0.80, 0.45),
        (-0.95, -0.410, 0.150, 0.130, 0.470, 2.6, 0.75, 0.50),
        (-1.45, -0.300, 0.085, 0.125, 0.380, 2.4, 0.75, 0.55),
        (-1.75, -0.230, 0.040, 0.125, 0.310, 2.2, 0.80, 0.70),
    ]
    mesh = body_loft(keys, "livery_red", per_segment=6, segs=36,
                     lower="carbon", lower_frac=0.0)
    inlet_keys = [
        (0.725, -0.545, 0.150, 0.330, 0.545, 3.0, 0.92, 0.8),
        (0.735, -0.545, 0.145, 0.334, 0.541, 3.0, 0.92, 0.8),
    ]
    mesh.merge(body_loft(inlet_keys, "cockpit", per_segment=1, segs=28))
    return mesh


def build_floor():
    # Plan-view width of the floor; thin carbon plate with an up-turned edge.
    plan = [
        # z,    half width
        (1.15, 0.30),
        (0.95, 0.62),
        (0.70, 0.80),
        (0.00, 0.82),
        (-0.90, 0.80),
        (-1.25, 0.72),
        (-1.40, 0.54),
        (-1.75, 0.52),
    ]
    rings = []
    for z, hw in spline_keys(plan, 5):
        ring = [(-hw, 0.0, z), (-hw, 0.028, z), (-hw + 0.02, 0.028, z),
                (-hw + 0.02, 0.012, z), (hw - 0.02, 0.012, z),
                (hw - 0.02, 0.028, z), (hw, 0.028, z), (hw, 0.0, z)]
        # Raise the edge lip slightly to suggest the floor edge wing.
        ring[1] = (ring[1][0], 0.045, z)
        ring[6] = (ring[6][0], 0.045, z)
        rings.append(ring)
    mesh = loft(rings, "carbon_dark")
    # Floor fences under the chassis leading edge.
    for x in (0.12, 0.24, 0.36):
        fence = [(1.05, 0.012), (1.05, 0.10), (0.45, 0.10), (0.25, 0.012)]
        mesh.merge(both_sides(plate(fence, -x - 0.004, -x + 0.004,
                                    "carbon_dark")))
    return mesh


def build_diffuser():
    mesh = Mesh()
    stations = []
    for i in range(9):
        t = i / 8
        z = lerp(-1.75, -2.40, t)
        y = 0.012 + 0.30 * (t ** 1.6)
        stations.append((z, y))
    rings = []
    for z, y in stations:
        hw = 0.52
        rings.append([(-hw, y, z), (-hw, y + 0.012, z), (hw, y + 0.012, z),
                      (hw, y, z)])
    mesh.merge(loft(rings, "carbon_dark"))
    # Side walls and vertical strakes.
    wall = [(-1.70, 0.0), (-1.70, 0.05), (-2.40, 0.34), (-2.40, 0.0)]
    for x in (0.52, 0.30, 0.12):
        mesh.merge(both_sides(plate(wall, -x - 0.006, -x + 0.006,
                                    "carbon_dark")))
    return mesh


def build_rear_crash_structure():
    keys = [
        (-2.00, 0.0, 0.090, 0.200, 0.360, 2.6, 0.9, 0.9),
        (-2.40, 0.0, 0.070, 0.220, 0.340, 2.6, 0.9, 0.9),
        (-2.68, 0.0, 0.050, 0.235, 0.320, 2.6, 0.9, 0.9),
    ]
    mesh = body_loft(keys, "carbon", per_segment=4, segs=20)
    light = [(-2.68, 0.0, 0.040, 0.245, 0.310, 3.0, 1.0, 1.0),
             (-2.70, 0.0, 0.040, 0.245, 0.310, 3.0, 1.0, 1.0)]
    mesh.merge(body_loft(light, "rain_light", per_segment=1, segs=16))
    return mesh


def build_halo():
    ring = smooth_path([
        (-0.29, 0.64, -0.02), (-0.29, 0.80, 0.08), (-0.28, 0.86, 0.26),
        (-0.22, 0.875, 0.50), (-0.10, 0.88, 0.66), (0.0, 0.88, 0.70),
        (0.10, 0.88, 0.66), (0.22, 0.875, 0.50), (0.28, 0.86, 0.26),
        (0.29, 0.80, 0.08), (0.29, 0.64, -0.02)], per_segment=5)
    mesh = tube(ring, 0.034, 0.022, "carbon", segs=14)
    pillar = smooth_path([(0.0, 0.88, 0.70), (0.0, 0.82, 0.80),
                          (0.0, 0.70, 0.88), (0.0, 0.655, 0.93)],
                         per_segment=4)
    mesh.merge(tube(pillar, 0.022, 0.03, "carbon", segs=12,
                    up=(1.0, 0.0, 0.0)))
    return mesh


def build_driver():
    mesh = ellipsoid((0.0, 0.79, 0.30), 0.118, 0.125, 0.145, "helmet")
    mesh.recolor(lambda c: c[2] > 0.36 and 0.77 < c[1] < 0.85, "visor")
    # Headrest pads either side of the helmet.
    for side in (-1, 1):
        pad = [(0.28, 0.0, 0.05, 0.62, 0.74, 3.0, 0.8, 1.0),
               (0.05, 0.0, 0.07, 0.62, 0.76, 3.0, 0.8, 1.0)]
        pad_mesh = body_loft(pad, "cockpit", per_segment=2, segs=16)
        mesh.merge(pad_mesh.transformed(
            lambda v, s=side: (v[0] + s * 0.17, v[1], v[2])))
    return mesh


def build_mirror():
    """Left mirror (housing + stalk)."""
    mesh = Mesh()
    housing = [(0.66, -0.50, 0.075, 0.700, 0.760, 3.0, 0.9, 0.9),
               (0.60, -0.50, 0.080, 0.698, 0.762, 3.0, 0.9, 0.9),
               (0.56, -0.50, 0.070, 0.705, 0.755, 3.0, 0.9, 0.9)]
    mesh.merge(body_loft(housing, "livery_red", per_segment=2, segs=20))
    mesh.merge(tube([(-0.32, 0.65, 0.66), (-0.44, 0.72, 0.62)],
                    0.016, 0.008, "carbon", segs=8))
    return mesh


def front_wing_parts():
    profile = airfoil(thickness=0.09, camber=0.05)
    # Mainplane: full span, stays fixed.
    main_stations = []
    for i in range(17):
        x = lerp(-0.92, 0.92, i / 16)
        ax = abs(x)
        lift = 0.0 if ax < 0.30 else 0.06 * ((ax - 0.30) / 0.62) ** 1.6
        main_stations.append((x, 2.84, 0.075 + lift, 0.30, 4.0 + 6 * lift / 0.06))
    mainplane = wing(main_stations, "carbon", profile)

    # Three flaps, one per hinge. (pivot LE z, LE y, chord, rest angle)
    flaps = [
        (2.58, 0.125, 0.170, 16.0, "livery_red"),
        (2.45, 0.180, 0.135, 28.0, "livery_white"),
        (2.34, 0.235, 0.105, 40.0, "livery_red"),
    ]
    flap_nodes = []
    for index, (le_z, le_y, chord, angle, mat) in enumerate(flaps):
        halves = Mesh()
        for side in (-1, 1):
            stations = []
            for i in range(9):
                t = i / 8
                x = side * lerp(0.26, 0.90, t)
                rise = 0.05 * t ** 1.8
                stations.append((x, le_z, le_y + rise, chord * (1 - 0.15 * t),
                                 angle + 8 * t))
            halves.merge(wing(stations, mat, profile))
        pivot = (0.0, le_y + rake(le_z), le_z)
        flap_mesh = raked(halves).transformed(lambda v, p=pivot: sub(v, p))
        name = "FrontWingPivot" if index == 0 else "FrontWingPivot%d" % (
            index + 1)
        child = Node("FrontWingFlap%d" % (index + 1), flap_mesh,
                     translation((0, 0, 0)))
        flap_nodes.append(Node(name, None, translation(pivot), [child]))

    endplate_profile = [(2.90, 0.01), (2.90, 0.15), (2.70, 0.26),
                        (2.44, 0.33), (2.24, 0.345), (2.16, 0.30),
                        (2.20, 0.01)]
    endplate = plate(endplate_profile, -0.935, -0.92, "carbon")
    endplate.merge(plate([(2.70, 0.245), (2.44, 0.315), (2.24, 0.33),
                          (2.17, 0.295), (2.24, 0.355), (2.44, 0.335),
                          (2.70, 0.27), (2.90, 0.16), (2.90, 0.14)],
                         -0.938, -0.917, "livery_red"))
    return mainplane, flap_nodes, endplate


def rear_wing_parts():
    profile = airfoil(thickness=0.11, camber=0.07)
    main_stations = []
    for i in range(13):
        x = lerp(-0.47, 0.47, i / 12)
        dip = 0.025 * (1 - (x / 0.47) ** 2)    # "spoon" centre
        main_stations.append((x, -2.38, 0.78 - dip, 0.29, 10.0))
    mainplane = wing(main_stations, "carbon", profile)
    flap_stations = []
    for i in range(13):
        x = lerp(-0.47, 0.47, i / 12)
        flap_stations.append((x, -2.61, 0.835, 0.20, 38.0))
    flap = wing(flap_stations, "livery_red", profile)
    flap.recolor(lambda c: c[1] > 0.93, "livery_white")

    endplate_profile = [(-2.56, 0.32), (-2.32, 0.60), (-2.30, 0.84),
                        (-2.40, 0.96), (-2.74, 0.985), (-2.83, 0.93),
                        (-2.84, 0.62), (-2.76, 0.32)]
    endplate = plate(endplate_profile, -0.495, -0.48, "carbon")
    endplate.merge(plate([(-2.32, 0.84), (-2.40, 0.94), (-2.74, 0.965),
                          (-2.82, 0.92), (-2.845, 0.93), (-2.74, 0.988),
                          (-2.40, 0.963), (-2.30, 0.84)],
                         -0.498, -0.477, "livery_red"))

    beam = []
    for i in range(11):
        x = lerp(-0.48, 0.48, i / 10)
        beam.append((x, -2.52, 0.34, 0.16, 8.0))
    beam_wing = wing(beam, "carbon", airfoil(thickness=0.12, camber=0.05))
    beam2 = [(x, le_z - 0.13, le_y + 0.05, 0.12, 25.0)
             for x, le_z, le_y, _, _ in beam]
    beam_wing.merge(wing(beam2, "carbon", airfoil(thickness=0.12,
                                                  camber=0.05)))

    pylon = plate([(-2.30, 0.33), (-2.40, 0.77), (-2.52, 0.79),
                   (-2.50, 0.33)], -0.012, 0.012, "carbon")
    return mainplane, flap, endplate, beam_wing, pylon


# --------------------------------------------------------------------------
# Wheels and suspension
# --------------------------------------------------------------------------
def tyre_profile(width):
    hw = width / 2
    shoulder = 0.055
    pts = []
    # Inner bead -> outboard sidewall -> shoulder -> tread -> inboard.
    pts.append((RIM_RADIUS, hw - 0.012))
    for i in range(4):
        r = lerp(RIM_RADIUS + 0.01, TYRE_RADIUS - shoulder, i / 3)
        bulge = 0.012 * math.sin(math.pi * i / 3)
        pts.append((r, hw + bulge))
    for i in range(1, 7):
        a = (math.pi / 2) * i / 6
        pts.append((TYRE_RADIUS - shoulder + shoulder * math.sin(a),
                    hw - shoulder + shoulder * math.cos(a)))
    tread_mid = [(TYRE_RADIUS, lerp(hw - shoulder, -(hw - shoulder), t))
                 for t in (0.33, 0.66)]
    pts.extend(tread_mid)
    mirrored = [(r, -a) for r, a in reversed(pts)]
    return pts + mirrored[1:]


def wheel(prefix, center, width, side):
    """Returns nodes for one wheel assembly. side = +1 for x > 0."""
    hw = width / 2
    tyre = revolve(tyre_profile(width), center, side, "rubber", segs=56)

    band = Mesh()
    for face in (1, -1):
        prof = [(0.272, face * (hw + 0.004)), (0.300, face * (hw + 0.008)),
                (0.300, face * (hw + 0.012)), (0.272, face * (hw + 0.009))]
        band.merge(revolve(prof, center, side, "band", segs=56))

    # Wheel cover (outboard), rim lip and recessed inner face.
    rim_prof = [(0.0, hw - 0.005), (0.08, hw - 0.012),
                (RIM_RADIUS - 0.01, hw - 0.02), (RIM_RADIUS, hw - 0.008),
                (RIM_RADIUS, -hw + 0.01), (0.10, -hw + 0.05),
                (0.0, -hw + 0.05)]
    hub = revolve(rim_prof, center, side, "rim", segs=40)
    hub.recolor(lambda c: math.hypot(c[1] - center[1], c[2] - center[2])
                > RIM_RADIUS - 0.03, "livery_red")
    nut = [(0.0, hw + 0.03), (0.035, hw + 0.03), (0.045, hw), (0.0, hw)]
    hub.merge(revolve(nut, center, side, "metal", segs=12))
    # Inboard brake duct / upright fairing (hidden mostly inside the rim).
    duct_c = (center[0] - side * (hw - 0.02), center[1], center[2])
    hub.merge(revolve([(0.0, 0.0), (0.18, 0.0), (0.18, -0.06), (0.0, -0.06)],
                      duct_c, side, "carbon_dark", segs=20))

    return [
        part(prefix + "Wheel", tyre, origin=center),
        part(prefix + "TireBand", band, origin=center),
        part(prefix + "Hub", hub, origin=center),
    ]


def link_node(name, outer, inner, width=0.05, thickness=0.014):
    """Suspension member whose local +Z column spans outer -> inner."""
    inner = (inner[0], inner[1] + rake(inner[2]), inner[2])
    span = sub(inner, outer)
    z_axis = normalize(span)
    x_axis = cross((0.0, 1.0, 0.0), z_axis)
    if length(x_axis) < 1e-6:
        x_axis = (1.0, 0.0, 0.0)
    x_axis = normalize(x_axis)
    y_axis = normalize(cross(z_axis, x_axis))
    matrix = [x_axis[0], x_axis[1], x_axis[2], 0,
              y_axis[0], y_axis[1], y_axis[2], 0,
              span[0], span[1], span[2], 0,
              outer[0], outer[1], outer[2], 1]
    mesh = Mesh()
    segs = 10
    rings = []
    for z in (0.0, 1.0):
        rings.append([(width / 2 * math.cos(2 * math.pi * k / segs),
                       thickness / 2 * math.sin(2 * math.pi * k / segs), z)
                      for k in range(segs)])
    mesh.merge(loft(rings, "carbon"))
    return Node(name, mesh, matrix)


def suspension(prefix, side, front):
    s = side
    nodes = []
    if front:
        wc = (s * FRONT_TRACK_HALF, TYRE_RADIUS, FRONT_AXLE_Z)
        up_o = (s * 0.66, 0.53, FRONT_AXLE_Z)
        lo_o = (s * 0.69, 0.20, FRONT_AXLE_Z)
        links = [
            ("UpperFwd", up_o, (s * 0.20, 0.50, 2.08), 0.045, 0.014),
            ("UpperAft", up_o, (s * 0.25, 0.50, 1.48), 0.045, 0.014),
            ("LowerFwd", lo_o, (s * 0.17, 0.20, 2.12), 0.05, 0.016),
            ("LowerAft", lo_o, (s * 0.25, 0.17, 1.42), 0.05, 0.016),
            ("Pushrod", (s * 0.67, 0.23, FRONT_AXLE_Z - 0.02),
             (s * 0.20, 0.55, 1.66), 0.026, 0.026),
            ("TrackRod", (s * 0.66, 0.33, FRONT_AXLE_Z + 0.10),
             (s * 0.19, 0.33, 1.95), 0.03, 0.012),
        ]
    else:
        wc = (s * REAR_TRACK_HALF, TYRE_RADIUS, REAR_AXLE_Z)
        up_o = (s * 0.60, 0.50, REAR_AXLE_Z)
        lo_o = (s * 0.61, 0.20, REAR_AXLE_Z)
        links = [
            ("UpperFwd", up_o, (s * 0.14, 0.44, -1.50), 0.045, 0.014),
            ("UpperAft", up_o, (s * 0.12, 0.42, -2.05), 0.045, 0.014),
            ("LowerFwd", lo_o, (s * 0.15, 0.17, -1.45), 0.05, 0.016),
            ("LowerAft", lo_o, (s * 0.11, 0.19, -2.05), 0.05, 0.016),
            ("Pullrod", (s * 0.60, 0.47, REAR_AXLE_Z + 0.03),
             (s * 0.13, 0.20, -1.70), 0.026, 0.026),
            ("ToeLink", (s * 0.60, 0.30, REAR_AXLE_Z - 0.12),
             (s * 0.12, 0.28, -2.08), 0.03, 0.012),
        ]
    del wc
    for name, outer, inner, w, t in links:
        nodes.append(link_node(prefix + name + "Link", outer, inner, w, t))
    return nodes


# --------------------------------------------------------------------------
# Assembly
# --------------------------------------------------------------------------
def build_car():
    children = []

    def body(name, mesh):
        children.append(part(name, raked(mesh)))

    body("Nose", build_nose())
    body("Chassis", build_chassis())
    body("EngineCover", build_engine_cover())
    body("RollHoop", build_roll_hoop())
    body("EngineFin", build_engine_fin())
    left_pod = build_sidepod()
    body("SidepodLeft", left_pod)
    body("SidepodRight", mirror_x(left_pod))
    body("Floor", build_floor())
    body("Diffuser", build_diffuser())
    body("RearCrashStructure", build_rear_crash_structure())
    body("Halo", build_halo())
    body("Driver", build_driver())
    mirror = build_mirror()
    body("MirrorLeft", mirror)
    body("MirrorRight", mirror_x(mirror))

    fw_main, fw_flaps, fw_endplate = front_wing_parts()
    body("FrontWingMainplane", fw_main)
    body("FrontWingLeftEndplate", fw_endplate)
    body("FrontWingRightEndplate", mirror_x(fw_endplate))
    children.extend(fw_flaps)

    rw_main, rw_flap, rw_endplate, beam, pylon = rear_wing_parts()
    body("RearWingLeftEndplate", rw_endplate)
    body("RearWingRightEndplate", mirror_x(rw_endplate))
    body("RearBeamWing", beam)
    body("RearWingPylon", pylon)
    rw_pivot = (0.0, 0.80 + rake(-2.50), -2.50)
    rw_children = [
        Node("RearWingMainplane",
             raked(rw_main).transformed(lambda v: sub(v, rw_pivot)),
             translation((0, 0, 0))),
        Node("RearWingFlap",
             raked(rw_flap).transformed(lambda v: sub(v, rw_pivot)),
             translation((0, 0, 0))),
    ]
    children.append(Node("RearWingPivot", None, translation(rw_pivot),
                         rw_children))

    corners = [
        ("FrontLeft", -1, True), ("FrontRight", 1, True),
        ("RearLeft", -1, False), ("RearRight", 1, False),
    ]
    for prefix, side, front in corners:
        if front:
            center = (side * FRONT_TRACK_HALF, TYRE_RADIUS, FRONT_AXLE_Z)
            width = FRONT_TYRE_WIDTH
        else:
            center = (side * REAR_TRACK_HALF, TYRE_RADIUS, REAR_AXLE_Z)
            width = REAR_TYRE_WIDTH
        children.extend(wheel(prefix, center, width, side))
        children.extend(suspension(prefix, side, front))

    return Node("world", None, None, children)


# --------------------------------------------------------------------------
# Normals
# --------------------------------------------------------------------------
def welded(mesh):
    """Merge vertices at identical positions (closes revolve/loft seams)."""
    out = Mesh()
    lookup = {}
    remap = []
    for v in mesh.verts:
        key = (round(v[0], 6), round(v[1], 6), round(v[2], 6))
        if key not in lookup:
            lookup[key] = out.add_vertex(v)
        remap.append(lookup[key])
    for a, b, c, mat in mesh.tris:
        a, b, c = remap[a], remap[b], remap[c]
        if a != b and b != c and a != c:
            out.add_tri(a, b, c, mat)
    return out


def corner_normals(mesh):
    """Per-corner smooth normals with a crease angle.

    The viewer lights with |N.L|, so normal sign is irrelevant; neighbouring
    faces are flipped to agree before averaging, which keeps mixed-winding
    caps and lofts from cancelling out."""
    cos_crease = math.cos(math.radians(CREASE_DEG))
    face_n = []
    face_u = []
    for a, b, c, _ in mesh.tris:
        pa, pb, pc = mesh.verts[a], mesh.verts[b], mesh.verts[c]
        n = cross(sub(pb, pa), sub(pc, pa))   # area weighted
        face_n.append(n)
        face_u.append(normalize(n))
    vert_faces = [[] for _ in mesh.verts]
    for f, (a, b, c, _) in enumerate(mesh.tris):
        vert_faces[a].append(f)
        vert_faces[b].append(f)
        vert_faces[c].append(f)
    result = []
    for f, tri in enumerate(mesh.tris):
        nf = face_u[f]
        corners = []
        for v in tri[:3]:
            acc = (0.0, 0.0, 0.0)
            for g in vert_faces[v]:
                d = dot(face_u[g], nf)
                ng = face_n[g]
                if d < 0:
                    d = -d
                    ng = scale(ng, -1.0)
                if d >= cos_crease:
                    acc = add(acc, ng)
            n = normalize(acc)
            corners.append(n if length(n) > 0.5 else nf)
        result.append(corners)
    return result


# --------------------------------------------------------------------------
# glTF writer
# --------------------------------------------------------------------------
def write_glb(root, path):
    gltf = {
        "asset": {"version": "2.0",
                  "generator": "Apex Labs generate_formula_car.py"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [],
        "meshes": [],
        "materials": [],
        "accessors": [],
        "bufferViews": [],
        "buffers": [],
    }
    for name in MATERIAL_ORDER:
        r, g, b = MATERIALS[name]
        gltf["materials"].append({
            "name": name,
            "pbrMetallicRoughness": {"baseColorFactor": [r, g, b, 1.0],
                                     "metallicFactor": 0.0,
                                     "roughnessFactor": 0.6},
        })
    blob = bytearray()

    def add_view(data, target):
        while len(blob) % 4:
            blob.append(0)
        offset = len(blob)
        blob.extend(data)
        gltf["bufferViews"].append({"buffer": 0, "byteOffset": offset,
                                    "byteLength": len(data),
                                    "target": target})
        return len(gltf["bufferViews"]) - 1

    def add_mesh(name, mesh):
        mesh = welded(mesh)
        normals = corner_normals(mesh)
        primitives = []
        by_mat = {}
        for t, (a, b, c, mat) in enumerate(mesh.tris):
            by_mat.setdefault(mat, []).append(t)
        for mat in MATERIAL_ORDER:
            tri_ids = by_mat.get(mat)
            if not tri_ids:
                continue
            remap = {}
            positions = []
            vnormals = []
            indices = []
            for t in tri_ids:
                for corner in range(3):
                    v = mesh.tris[t][corner]
                    n = normals[t][corner]
                    key = (v, round(n[0], 4), round(n[1], 4), round(n[2], 4))
                    if key not in remap:
                        remap[key] = len(positions)
                        positions.append(mesh.verts[v])
                        vnormals.append(n)
                    indices.append(remap[key])
            pos_bytes = b"".join(struct.pack("<3f", *p) for p in positions)
            nrm_bytes = b"".join(struct.pack("<3f", *n) for n in vnormals)
            idx_bytes = struct.pack("<%dI" % len(indices), *indices)
            pv = add_view(pos_bytes, 34962)
            nv = add_view(nrm_bytes, 34962)
            iv = add_view(idx_bytes, 34963)
            lo = [min(p[i] for p in positions) for i in range(3)]
            hi = [max(p[i] for p in positions) for i in range(3)]
            gltf["accessors"].append({"bufferView": pv, "componentType": 5126,
                                      "count": len(positions), "type": "VEC3",
                                      "min": lo, "max": hi})
            pa = len(gltf["accessors"]) - 1
            gltf["accessors"].append({"bufferView": nv, "componentType": 5126,
                                      "count": len(vnormals), "type": "VEC3"})
            na = len(gltf["accessors"]) - 1
            gltf["accessors"].append({"bufferView": iv, "componentType": 5125,
                                      "count": len(indices),
                                      "type": "SCALAR"})
            ia = len(gltf["accessors"]) - 1
            primitives.append({"attributes": {"POSITION": pa, "NORMAL": na},
                               "indices": ia,
                               "material": MATERIAL_ORDER.index(mat),
                               "mode": 4})
        gltf["meshes"].append({"name": name + "_Mesh",
                               "primitives": primitives})
        return len(gltf["meshes"]) - 1

    def add_node(node):
        index = len(gltf["nodes"])
        entry = {"name": node.name}
        gltf["nodes"].append(entry)
        if node.matrix is not None:
            entry["matrix"] = [float(v) for v in node.matrix]
        if node.mesh is not None and node.mesh.tris:
            entry["mesh"] = add_mesh(node.name, node.mesh)
        if node.children:
            entry["children"] = [add_node(c) for c in node.children]
        return index

    add_node(root)
    while len(blob) % 4:
        blob.append(0)
    gltf["buffers"].append({"byteLength": len(blob)})

    json_bytes = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    while len(json_bytes) % 4:
        json_bytes += b" "
    total = 12 + 8 + len(json_bytes) + 8 + len(blob)
    with open(path, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, total))
        f.write(struct.pack("<II", len(json_bytes), 0x4E4F534A))
        f.write(json_bytes)
        f.write(struct.pack("<II", len(blob), 0x004E4942))
        f.write(blob)
    tri_count = sum(a["count"] for a in gltf["accessors"]
                    if a["type"] == "SCALAR") // 3
    return len(gltf["nodes"]), tri_count, total


def main():
    root = build_car()
    nodes, tris, size = write_glb(root, OUT_PATH)
    print("Wrote %s (%d nodes, %d triangles, %.1f KB)" %
          (OUT_PATH, nodes, tris, size / 1024))


if __name__ == "__main__":
    main()
