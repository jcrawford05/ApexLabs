"""Solver input and output types. All values are SI (see ``units.py``).

These are the physics-side structures, separate from the desktop UI structs
(``Vehicle``, ``Track``, ``Weather``, ...). ``params.py`` builds them from
JSON. Fields are added by the phase that first needs them, so a field that is
not here yet belongs to a module that has not been written.
"""

from dataclasses import dataclass

# ---------------------------------------------------------------- components


@dataclass(frozen=True)
class PowerUnit:
    name: str
    mass_kg: float
    max_omega_rad_s: float
    map_scales: dict[str, float]  # power map name -> torque scale k_map
    torque_curve: tuple[tuple[float, float], ...]  # (omega rad/s, torque N.m), rising omega
    gear_ratios: tuple[float, ...]  # i_1 .. i_N, first gear first
    driveline_efficiency: float
    engine_inertia_kg_m2: float
    wheel_inertia_total_kg_m2: float  # all four wheels


@dataclass(frozen=True)
class TireCompound:
    name: str
    short_name: str
    mass_kg: float  # nominal mass of the full set of four
    peak_grip_coeff: float  # database name; the friction coefficient mu_ref of C4
    optimal_temp_k: float  # database: optimal_temp_c
    wear_rate_per_m: float
    load_sensitivity: float  # k_ls: fractional grip lost per reference load of extra load
    reference_load_n: float  # F_ref: load per tire at which the friction coefficient is mu_ref
    optimal_pressure_pa: float  # p_opt, cold, absolute
    pressure_loss_per_pa2: float  # k_p: grip lost per Pa^2 away from p_opt


@dataclass(frozen=True)
class Wing:
    """One wing (C2): a finite wing in free air, with an optional ground effect."""

    area_m2: float  # reference (plan) area A
    aspect_ratio: float  # AR
    efficiency: float  # Oswald-type e in the induced drag
    cd0: float  # profile drag coefficient
    zero_lift_angle_rad: float  # alpha_0, negative for a cambered wing
    stall_angle_rad: float  # alpha is clamped here (linear region only)
    lift_slope_per_rad: float  # 2D slope a_0, 2 pi in thin-airfoil theory
    ground_effect_gain: float  # CL rises by this fraction per unit of relative height lost
    ref_height_m: float  # ride height at which the ground effect is 1 (0 = none)


@dataclass(frozen=True)
class Floor:
    """The underbody (C2): its downforce is an outcome of ride height and rake."""

    area_m2: float
    cl_ref: float  # C_L at the reference ride height and rake, before the era scale
    cd0: float
    drag_k: float  # k_f in C_D = cd0 + k_f * C_L^2
    aero_balance_front: float  # share of floor downforce on the front axle
    ref_height_m: float  # front ride height at which the floor curve is 1
    peak_height_m: float  # below this the floor gains nothing more
    stall_height_m: float  # below this the floor collapses
    collapse_width_m: float  # downforce reaches zero this far below stall_height_m
    ground_effect_gain: float
    ref_rake_rad: float
    rake_gain_per_rad: float


@dataclass(frozen=True)
class AeroPackage:
    name: str
    mass_kg: float
    front_wing: Wing
    rear_wing: Wing
    floor: Floor
    body_drag_area_m2: float  # C_D * A of body, wheels and cooling (no lift)


POSITION_PARTS = (
    "base",
    "driver",
    "engine",
    "tires",
    "brakes",
    "aero",
    "fuel",
    "mandatory_ballast",
)


@dataclass(frozen=True)
class Chassis:
    name: str
    mass_kg: float  # chassis, bodywork, suspension, cooling, electronics (C1)
    driver_mass_kg: float  # driver, seat and kit
    wheelbase_m: float
    cg_height_m: float
    tire_radius_m: float
    front_ride_stiffness_n_per_m: float  # axle spring plus tire, for the ride height drop
    rear_ride_stiffness_n_per_m: float
    # Longitudinal position of each part, as a fraction of the wheelbase
    # behind the front axle. Keys: POSITION_PARTS.
    position_frac: dict[str, float]


@dataclass(frozen=True)
class BrakeSet:
    name: str
    mass_kg: float


@dataclass(frozen=True)
class RegulationRule:
    key: str
    value: float | str | bool
    unit: str
    severity: str  # "hard", "warn" or "info"
    source_article: str


@dataclass(frozen=True)
class RegulationEra:
    name: str
    is_sandbox: bool
    source: str  # the regulation text the rule values were read from
    rules: dict[str, RegulationRule]


@dataclass(frozen=True)
class Calibration:
    sea_level_pressure_pa: float
    c_rr0: float  # C6: C_rr = c_rr0 + c_rr2 * v^2
    c_rr2_s2_per_m2: float


# ----------------------------------------------------------------------- car


@dataclass(frozen=True)
class CarSetup:
    """The settings a user changes on the Car Setup screen."""

    front_wing_rad: float
    rear_wing_rad: float
    front_ride_height_m: float
    rear_ride_height_m: float
    pressure_front_pa: float  # cold, gauge
    pressure_rear_pa: float  # cold, gauge
    power_map: str
    final_drive: float
    shift_omega_rad_s: float
    ballast_kg: float
    ballast_front_frac: float  # 0..1
    brake_bias_front: float  # 0..1
    brake_cooling: str  # "Closed", "Standard" or "Open"


@dataclass(frozen=True)
class CarParams:
    name: str
    setup: CarSetup
    power_unit: PowerUnit
    tire: TireCompound
    aero: AeroPackage
    chassis: Chassis
    brakes: BrakeSet
    era: RegulationEra


# --------------------------------------------------------------------- track

SEGMENT_TYPES = ("straight", "braking", "corner")


@dataclass(frozen=True)
class TrackSegment:
    seq: int
    name: str
    type: str  # one of SEGMENT_TYPES
    sector: int
    length_m: float
    radius_m: float  # 0 unless type == "corner"

    @property
    def curvature_per_m(self) -> float:
        return 1.0 / self.radius_m if self.type == "corner" else 0.0


@dataclass(frozen=True)
class TrackModel:
    """Segment-level track. Phase P2 adds the points every ds that C8 solves on."""

    name: str
    segments: tuple[TrackSegment, ...]
    # Optional (x, y) outline in metres, evenly spaced, from the start line round
    # the lap (the closing step back to the start is implied). When present the
    # solver takes the curvature from it and the segments only name the parts.
    geometry_m: tuple[tuple[float, float], ...] | None = None
    # Height in metres of each outline point, when the outline has them.
    elevation_m: tuple[float, ...] | None = None

    @property
    def length_m(self) -> float:
        return sum(s.length_m for s in self.segments)

    @property
    def corner_count(self) -> int:
        return sum(1 for s in self.segments if s.type == "corner")

    @property
    def sector_count(self) -> int:
        return len({s.sector for s in self.segments})


# ------------------------------------------------------- environment and run

GRIP_STATES = ("Green", "Rubbered-in", "Dusty")


@dataclass(frozen=True)
class Environment:
    preset: str
    air_temp_k: float
    track_temp_k: float
    relative_humidity: float  # 0..1
    wind_speed_m_s: float
    rain_frac: float  # 0..1
    grip_state: str  # one of GRIP_STATES
    roughness_frac: float  # 0..1
    track_evolution: bool
    sea_level_pressure_pa: float


@dataclass(frozen=True)
class SolverConfig:
    ds_m: float  # C8 distance step
    telemetry_spacing_m: float
    laps: int
    standing_start: bool
    start_fuel_kg: float


@dataclass(frozen=True)
class LapSolution:
    """One solved lap on a grid of ``n`` equal steps of length ``ds_m``.

    Node channels have ``n + 1`` values (node 0 is the start line and node n
    the finish line). Step channels have ``n`` values; step i runs from node i
    to node i + 1.
    """

    ds_m: float
    standing_start: bool

    # Node channels
    distance_m: tuple[float, ...]
    speed_m_s: tuple[float, ...]
    time_s: tuple[float, ...]  # elapsed time on reaching each node

    # Step channels
    a_x_m_s2: tuple[float, ...]  # longitudinal acceleration, negative when slowing
    a_y_m_s2: tuple[float, ...]  # lateral acceleration at the step's first node
    gear: tuple[int, ...]
    engine_omega_rad_s: tuple[float, ...]
    throttle: tuple[float, ...]  # 0..1, drive force used / drive force available
    brake: tuple[float, ...]  # 0..1, brake force used / brake force available
    drive_force_n: tuple[float, ...]
    brake_force_n: tuple[float, ...]
    resistance_force_n: tuple[float, ...]  # drag + rolling resistance
    downforce_n: tuple[float, ...]
    segment: tuple[int, ...]  # index into TrackModel.segments
    sector: tuple[int, ...]

    # Totals
    lap_time_s: float
    sector_times_s: tuple[float, ...]
    segment_times_s: tuple[float, ...]
    segment_min_speed_m_s: tuple[float, ...]
    segment_peak_brake_m_s2: tuple[float, ...]  # largest deceleration, 0 if none
    top_speed_m_s: float
    top_speed_at_m: float
