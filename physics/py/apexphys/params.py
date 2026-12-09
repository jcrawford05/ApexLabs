"""JSON loading: parameter files, car files and track files.

The files use the units people edit them in (psi, mm, degrees, rpm, kW,
percent, degrees Celsius). Everything is converted to SI here, so the rest of
the package never sees a non-SI value.
"""

import json
from dataclasses import dataclass
from pathlib import Path

from apexphys import units
from apexphys.types import (
    BRAKE_COOLING,
    GRIP_STATES,
    POSITION_PARTS,
    SEGMENT_TYPES,
    AeroPackage,
    BrakeSet,
    Calibration,
    CarParams,
    CarSetup,
    Chassis,
    ConditionsCalibration,
    Environment,
    Floor,
    PowerUnit,
    RegulationEra,
    RegulationRule,
    SolverConfig,
    TireCompound,
    TrackModel,
    TrackSegment,
    Wing,
)

# physics/py/apexphys/params.py -> physics/data
DEFAULT_DATA_DIR = Path(__file__).resolve().parents[2] / "data"

SCHEMA_VERSION = 1
WET_STATES = ("dry", "damp", "wet")
# Setup keys that older car files still carry but the model no longer uses.
# floor_load_pct: floor load is now calculated from ride height, rake and the
# era (Core page, C2), not set by the user.
IGNORED_SETUP_KEYS = ("floor_load_pct",)
RULE_SEVERITIES = ("hard", "warn", "info")

# Desktop UI defaults (desktop/src/vehicle.h) for the setup fields. A car file
# only has to list the ones it changes.
UI_DEFAULT_SETUP = {
    "front_wing_angle_deg": 8.0,
    "rear_wing_angle_deg": 12.0,
    "front_ride_height_mm": 31.0,
    "rear_ride_height_mm": 78.0,
    "tire_pressure_front_psi": 22.5,
    "tire_pressure_rear_psi": 21.8,
    "power_map": "Race",
    "final_drive": 3.2,
    "shift_rpm": 14500.0,
    "ballast_kg": 5.0,
    "ballast_front_pct": 50.0,
    "brake_bias_front_pct": 57.0,
    "brake_cooling": "Standard",
}


class ParamError(ValueError):
    """A parameter, car or track file is missing, malformed or inconsistent."""


@dataclass(frozen=True)
class PhysicsData:
    """Everything in ``physics/data``, keyed by component name."""

    power_units: dict[str, PowerUnit]
    tire_compounds: dict[str, TireCompound]
    aero_packages: dict[str, AeroPackage]
    chassis: dict[str, Chassis]
    brake_sets: dict[str, BrakeSet]
    eras: dict[str, RegulationEra]
    default_era: RegulationEra
    calibration: Calibration


# ------------------------------------------------------------------- helpers


def _read_json(path: Path) -> dict:
    path = Path(path)
    try:
        text = path.read_text(encoding="utf-8")
    except OSError as exc:
        raise ParamError(f"cannot read {path}: {exc.strerror}") from exc
    try:
        doc = json.loads(text)
    except json.JSONDecodeError as exc:
        raise ParamError(f"{path}: invalid JSON ({exc})") from exc
    if not isinstance(doc, dict):
        raise ParamError(f"{path}: top level must be a JSON object")
    version = doc.get("schema_version")
    if version != SCHEMA_VERSION:
        raise ParamError(
            f"{path}: schema_version is {version!r}, expected {SCHEMA_VERSION}"
        )
    return doc


def _get(obj: dict, key: str, where: str):
    if not isinstance(obj, dict) or key not in obj:
        raise ParamError(f"{where}: missing '{key}'")
    return obj[key]


def _num(obj: dict, key: str, where: str) -> float:
    value = _get(obj, key, where)
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ParamError(f"{where}: '{key}' must be a number, got {value!r}")
    return float(value)


def _positive(obj: dict, key: str, where: str) -> float:
    value = _num(obj, key, where)
    if value <= 0.0:
        raise ParamError(f"{where}: '{key}' must be positive, got {value!r}")
    return value


def _non_negative(obj: dict, key: str, where: str) -> float:
    value = _num(obj, key, where)
    if value < 0.0:
        raise ParamError(f"{where}: '{key}' must not be negative, got {value!r}")
    return value


def _choice(value, options: tuple[str, ...], key: str, where: str) -> str:
    if value not in options:
        raise ParamError(
            f"{where}: '{key}' is {value!r}, expected one of {', '.join(options)}"
        )
    return value


def _by_name(rows: list, build, where: str) -> dict:
    out = {}
    for i, row in enumerate(rows):
        item = build(row, f"{where}[{i}]")
        if item.name in out:
            raise ParamError(f"{where}: duplicate name '{item.name}'")
        out[item.name] = item
    return out


def _lookup(table: dict, name: str, kind: str, where: str):
    if name not in table:
        known = ", ".join(sorted(table)) or "none"
        raise ParamError(f"{where}: unknown {kind} '{name}' (known: {known})")
    return table[name]


# ----------------------------------------------------------- parameter files


def _power_unit(row: dict, where: str) -> PowerUnit:
    return PowerUnit(
        name=_get(row, "name", where),
        mass_kg=_num(row, "mass_kg", where),
        max_omega_rad_s=units.rpm_to_rad_s(_num(row, "max_rpm", where)),
        map_scales=_positive_numbers(row, "power_map_scale", where),
        torque_curve=_torque_curve(row, where),
        gear_ratios=_gear_ratios(row, where),
        driveline_efficiency=_num(row, "driveline_efficiency", where),
        engine_inertia_kg_m2=_num(row, "engine_inertia_kg_m2", where),
        wheel_inertia_total_kg_m2=_num(row, "wheel_inertia_total_kg_m2", where),
    )


def _positive_numbers(row: dict, key: str, where: str) -> dict[str, float]:
    table = _get(row, key, where)
    if not isinstance(table, dict) or not table:
        raise ParamError(f"{where}: '{key}' must be a non-empty JSON object")
    out = {name: _num(table, name, f"{where}.{key}") for name in table}
    if min(out.values()) <= 0.0:
        raise ParamError(f"{where}: '{key}' values must be positive")
    return out


def _torque_curve(row: dict, where: str) -> tuple[tuple[float, float], ...]:
    key = "torque_curve_rpm_nm"
    points = _get(row, key, where)
    try:
        curve = tuple((units.rpm_to_rad_s(float(n)), float(t)) for n, t in points)
    except (TypeError, ValueError) as exc:
        raise ParamError(f"{where}: '{key}' must be a list of [rpm, N.m] pairs") from exc
    if len(curve) < 2:
        raise ParamError(f"{where}: '{key}' needs at least two points")
    if any(b[0] <= a[0] for a, b in zip(curve, curve[1:])):
        raise ParamError(f"{where}: '{key}' rpm values must increase")
    if any(t <= 0.0 for _, t in curve):
        raise ParamError(f"{where}: '{key}' torques must be positive")
    max_omega = units.rpm_to_rad_s(_num(row, "max_rpm", where))
    if curve[-1][0] < max_omega * (1.0 - 1e-9):
        raise ParamError(f"{where}: '{key}' must reach max_rpm")
    return curve


def _gear_ratios(row: dict, where: str) -> tuple[float, ...]:
    ratios = _get(row, "gear_ratios", where)
    if (
        not isinstance(ratios, list)
        or not ratios
        or any(isinstance(r, bool) or not isinstance(r, (int, float)) for r in ratios)
    ):
        raise ParamError(f"{where}: 'gear_ratios' must be a non-empty list of numbers")
    if ratios[-1] <= 0.0 or any(b >= a for a, b in zip(ratios, ratios[1:])):
        raise ParamError(f"{where}: 'gear_ratios' must be positive and decreasing")
    return tuple(float(r) for r in ratios)


def _tire_compound(row: dict, where: str) -> TireCompound:
    return TireCompound(
        name=_get(row, "name", where),
        short_name=_get(row, "short", where),
        mass_kg=_num(row, "mass_kg", where),
        peak_grip_coeff=_num(row, "peak_grip_coeff", where),
        optimal_temp_k=units.c_to_k(_num(row, "optimal_temp_c", where)),
        wear_rate_per_m=_num(row, "wear_rate_per_km", where) / 1000.0,
        load_sensitivity=_non_negative(row, "tire_load_sensitivity_k", where),
        reference_load_n=_positive(row, "tire_reference_load_n", where),
        optimal_pressure_pa=units.gauge_to_abs(
            units.psi_to_pa(_positive(row, "tire_pressure_optimal_psi", where)),
            units.STANDARD_SEA_LEVEL_PRESSURE_PA,
        ),
        pressure_loss_per_pa2=_non_negative(row, "tire_pressure_loss_per_psi2", where)
        / units.PA_PER_PSI**2,
        wet_grip_factors=_factor_triple(
            _get(row, "wet_grip_factors", where), WET_STATES, f"{where}: wet_grip_factors"
        ),
        optimal_track_temp_k=units.c_to_k(_num(row, "optimal_track_temp_c", where)),
        grip_loss_per_lap=_non_negative(row, "grip_loss_per_lap", where),
    )


def _factor_triple(obj: dict, keys: tuple[str, ...], where: str) -> tuple[float, ...]:
    """Positive factors keyed by ``keys``, in that order."""
    if not isinstance(obj, dict):
        raise ParamError(f"{where}: must be an object with keys {', '.join(keys)}")
    return tuple(_positive(obj, key, where) for key in keys)


def _conditions(obj: dict, where: str) -> ConditionsCalibration:
    rain = _get(obj, "rain", where)
    temp = _get(obj, "track_temperature", where)
    rough = _get(obj, "roughness", where)
    evo = _get(obj, "track_evolution", where)
    cooling = _get(obj, "brake_cooling", where)
    tire_temp = _get(obj, "tire_temperature_channel", where)
    damp = _positive(rain, "damp_rain_pct", f"{where}: rain")
    wet = _positive(rain, "wet_rain_pct", f"{where}: rain")
    if not damp < wet < 100.0:
        raise ParamError(f"{where}: rain needs 0 < damp_rain_pct < wet_rain_pct < 100")
    return ConditionsCalibration(
        damp_rain_frac=units.pct_to_frac(damp),
        wet_rain_frac=units.pct_to_frac(wet),
        standing_water_factor=_positive(rain, "standing_water_factor", f"{where}: rain"),
        track_temp_loss_per_k2=_non_negative(temp, "grip_loss_per_k2", f"{where}: track_temperature"),
        track_temp_min_factor=_positive(temp, "min_factor", f"{where}: track_temperature"),
        grip_state_factors=_factor_triple(
            _get(obj, "grip_state_factors", where), GRIP_STATES, f"{where}: grip_state_factors"
        ),
        roughness_grip_loss=_non_negative(rough, "grip_loss_at_100_pct", f"{where}: roughness"),
        roughness_floor_loss=_non_negative(rough, "floor_loss_at_100_pct", f"{where}: roughness"),
        evolution_gain_per_lap=_non_negative(evo, "grip_gain_per_lap", f"{where}: track_evolution"),
        evolution_max_gain=_non_negative(evo, "max_gain", f"{where}: track_evolution"),
        brake_cooling_drag_factors=_factor_triple(
            _get(cooling, "drag_factors", f"{where}: brake_cooling"),
            BRAKE_COOLING,
            f"{where}: brake_cooling.drag_factors",
        ),
        brake_cooling_brake_factors=_factor_triple(
            _get(cooling, "brake_force_factors", f"{where}: brake_cooling"),
            BRAKE_COOLING,
            f"{where}: brake_cooling.brake_force_factors",
        ),
        fuel_burn_kg_per_m=_non_negative(obj, "fuel_burn_kg_per_km", where) / 1000.0,
        wind_from_rad=units.deg_to_rad(_num(obj, "wind_from_deg", where)),
        tire_temp_k_per_g=_num(tire_temp, "rise_k_per_g", f"{where}: tire_temperature_channel"),
        tire_temp_reference_g=_num(tire_temp, "reference_g", f"{where}: tire_temperature_channel"),
        tire_temp_track_coupling=_num(
            tire_temp, "track_coupling", f"{where}: tire_temperature_channel"
        ),
        tire_temp_rain_cooling_k=_num(
            tire_temp, "rain_cooling_k", f"{where}: tire_temperature_channel"
        ),
    )


def _wing(row: dict, prefix: str, where: str, ground_effect: bool) -> Wing:
    def num(suffix: str) -> float:
        return _num(row, f"{prefix}_{suffix}", where)

    wing = Wing(
        area_m2=num("area_m2"),
        aspect_ratio=num("aspect_ratio"),
        efficiency=num("efficiency"),
        cd0=num("cd0"),
        zero_lift_angle_rad=units.deg_to_rad(num("zero_lift_angle_deg")),
        stall_angle_rad=units.deg_to_rad(num("stall_angle_deg")),
        lift_slope_per_rad=num("lift_slope_per_rad"),
        ground_effect_gain=num("ground_effect_gain") if ground_effect else 0.0,
        ref_height_m=units.mm_to_m(num("ref_height_mm")) if ground_effect else 0.0,
    )
    if wing.area_m2 < 0.0 or wing.aspect_ratio <= 0.0 or not 0.0 < wing.efficiency <= 1.0:
        raise ParamError(
            f"{where}: {prefix} needs area >= 0, aspect ratio > 0 and 0 < efficiency <= 1"
        )
    if wing.stall_angle_rad <= wing.zero_lift_angle_rad:
        raise ParamError(f"{where}: {prefix}_stall_angle_deg must exceed the zero-lift angle")
    return wing


def _floor(row: dict, where: str) -> Floor:
    def num(suffix: str) -> float:
        return _num(row, f"aero_floor_{suffix}", where)

    floor = Floor(
        area_m2=num("area_m2"),
        cl_ref=num("cl_ref"),
        cd0=num("cd0"),
        drag_k=num("drag_k"),
        aero_balance_front=num("balance_front"),
        ref_height_m=units.mm_to_m(num("ref_height_mm")),
        peak_height_m=units.mm_to_m(num("peak_height_mm")),
        stall_height_m=units.mm_to_m(num("stall_height_mm")),
        collapse_width_m=units.mm_to_m(num("collapse_width_mm")),
        ground_effect_gain=num("ground_effect_gain"),
        ref_rake_rad=units.deg_to_rad(num("ref_rake_deg")),
        rake_gain_per_rad=num("rake_gain_per_rad"),
    )
    if not 0.0 <= floor.aero_balance_front <= 1.0:
        raise ParamError(f"{where}: aero_floor_balance_front must be between 0 and 1")
    if not 0.0 <= floor.stall_height_m <= floor.peak_height_m <= floor.ref_height_m:
        raise ParamError(f"{where}: floor heights must satisfy 0 <= stall <= peak <= ref")
    if floor.collapse_width_m <= 0.0 or floor.area_m2 < 0.0:
        raise ParamError(
            f"{where}: aero_floor_collapse_width_mm must be positive and the area not negative"
        )
    return floor


def _aero_package(row: dict, where: str) -> AeroPackage:
    return AeroPackage(
        name=_get(row, "name", where),
        mass_kg=_num(row, "mass_kg", where),
        front_wing=_wing(row, "aero_front_wing", where, ground_effect=True),
        rear_wing=_wing(row, "aero_rear_wing", where, ground_effect=False),
        floor=_floor(row, where),
        body_drag_area_m2=_num(row, "aero_body_drag_area_m2", where),
    )


def _chassis(row: dict, where: str) -> Chassis:
    return Chassis(
        name=_get(row, "name", where),
        mass_kg=_num(row, "mass_kg", where),
        driver_mass_kg=_num(row, "driver_mass_kg", where),
        wheelbase_m=_num(row, "wheelbase_m", where),
        cg_height_m=_num(row, "cg_height_m", where),
        tire_radius_m=_num(row, "tire_radius_m", where),
        front_ride_stiffness_n_per_m=_positive(row, "front_ride_stiffness_n_per_m", where),
        rear_ride_stiffness_n_per_m=_positive(row, "rear_ride_stiffness_n_per_m", where),
        position_frac={
            part: _num(_get(row, "position_frac", where), part, f"{where}.position_frac")
            for part in POSITION_PARTS
        },
    )


def _brake_set(row: dict, where: str) -> BrakeSet:
    return BrakeSet(name=_get(row, "name", where), mass_kg=_num(row, "mass_kg", where))


def _era(row: dict, where: str) -> RegulationEra:
    rules = {}
    for i, r in enumerate(_get(row, "rules", where)):
        rule_where = f"{where}.rules[{i}]"
        key = _get(r, "rule_key", rule_where)
        if key in rules:
            raise ParamError(f"{where}: duplicate rule '{key}'")
        rules[key] = RegulationRule(
            key=key,
            value=_get(r, "value", rule_where),
            unit=_get(r, "unit", rule_where),
            severity=_choice(
                _get(r, "severity", rule_where), RULE_SEVERITIES, "severity", rule_where
            ),
            source_article=_get(r, "source_article", rule_where),
        )
    return RegulationEra(
        name=_get(row, "name", where),
        is_sandbox=bool(_get(row, "is_sandbox", where)),
        source=row.get("source", ""),
        rules=rules,
    )


def load_physics_data(data_dir: Path | str = DEFAULT_DATA_DIR) -> PhysicsData:
    data_dir = Path(data_dir)

    def table(filename: str, key: str, build) -> dict:
        path = data_dir / filename
        return _by_name(_get(_read_json(path), key, str(path)), build, f"{path}: {key}")

    eras_path = data_dir / "regulation_eras.json"
    eras = table("regulation_eras.json", "eras", _era)
    default_era = _lookup(
        eras,
        _get(_read_json(eras_path), "default_era", str(eras_path)),
        "regulation era",
        f"{eras_path}: default_era",
    )
    calibration_path = data_dir / "calibration.json"
    calibration = _read_json(calibration_path)
    rolling = _get(calibration, "rolling_resistance", str(calibration_path))
    rolling_where = f"{calibration_path}: rolling_resistance"
    return PhysicsData(
        power_units=table("power_units.json", "power_units", _power_unit),
        tire_compounds=table("tire_compounds.json", "compounds", _tire_compound),
        aero_packages=table("aero_packages.json", "aero_packages", _aero_package),
        chassis=table("chassis.json", "chassis", _chassis),
        brake_sets=table("chassis.json", "brake_sets", _brake_set),
        eras=eras,
        default_era=default_era,
        calibration=Calibration(
            sea_level_pressure_pa=_num(
                calibration, "sea_level_pressure_pa", str(calibration_path)
            ),
            c_rr0=_num(rolling, "c0", rolling_where),
            c_rr2_s2_per_m2=_num(rolling, "c2_s2_per_m2", rolling_where),
            conditions=_conditions(
                _get(calibration, "conditions", str(calibration_path)),
                f"{calibration_path}: conditions",
            ),
        ),
    )


# ----------------------------------------------------------------- car files


def _setup(raw: dict, power_unit: PowerUnit, where: str) -> CarSetup:
    if not isinstance(raw, dict):
        raise ParamError(f"{where}: must be a JSON object")
    unknown = sorted(set(raw) - set(UI_DEFAULT_SETUP) - set(IGNORED_SETUP_KEYS))
    if unknown:
        raise ParamError(f"{where}: unknown setting(s) {', '.join(unknown)}")
    s = {**UI_DEFAULT_SETUP, **raw}
    return CarSetup(
        front_wing_rad=units.deg_to_rad(_num(s, "front_wing_angle_deg", where)),
        rear_wing_rad=units.deg_to_rad(_num(s, "rear_wing_angle_deg", where)),
        front_ride_height_m=units.mm_to_m(_num(s, "front_ride_height_mm", where)),
        rear_ride_height_m=units.mm_to_m(_num(s, "rear_ride_height_mm", where)),
        pressure_front_pa=units.psi_to_pa(_num(s, "tire_pressure_front_psi", where)),
        pressure_rear_pa=units.psi_to_pa(_num(s, "tire_pressure_rear_psi", where)),
        power_map=_choice(
            s["power_map"], tuple(power_unit.map_scales), "power_map", where
        ),
        final_drive=_num(s, "final_drive", where),
        shift_omega_rad_s=units.rpm_to_rad_s(_num(s, "shift_rpm", where)),
        ballast_kg=_num(s, "ballast_kg", where),
        ballast_front_frac=units.pct_to_frac(_num(s, "ballast_front_pct", where)),
        brake_bias_front=units.pct_to_frac(_num(s, "brake_bias_front_pct", where)),
        brake_cooling=_choice(s["brake_cooling"], BRAKE_COOLING, "brake_cooling", where),
    )


def load_car(path: Path | str, data: PhysicsData) -> CarParams:
    """Load a car file in the app's vehicle format (database/data/sample_vehicle.json).

    Components are resolved by name against ``physics/data``. The property
    blocks embedded in the car file are ignored.
    """
    path = Path(path)
    doc = _read_json(path)
    components = _get(doc, "components", str(path))

    def component(category: str, table: dict):
        where = f"{path}: components.{category}"
        name = _get(_get(components, category, f"{path}: components"), "name", where)
        return _lookup(table, name, category, where)

    power_unit = component("engine", data.power_units)
    return CarParams(
        name=_get(doc, "name", str(path)),
        setup=_setup(doc.get("setup", {}), power_unit, f"{path}: setup"),
        power_unit=power_unit,
        tire=component("tire", data.tire_compounds),
        aero=component("aero", data.aero_packages),
        chassis=component("chassis", data.chassis),
        brakes=component("brakes", data.brake_sets),
        era=_lookup(
            data.eras, _get(doc, "regulation", str(path)), "regulation era", str(path)
        ),
    )


# --------------------------------------------------------------- track files


def load_track(path: Path | str) -> TrackModel:
    """Load a track file in the app's format (database/data/sample_track.json)."""
    path = Path(path)
    doc = _read_json(path)
    rows = _get(doc, "segments", str(path))
    if not rows:
        raise ParamError(f"{path}: track has no segments")

    segments = []
    for i, row in enumerate(rows):
        where = f"{path}: segments[{i}]"
        seq = _get(row, "seq", where)
        if seq != i + 1:
            raise ParamError(f"{where}: 'seq' is {seq!r}, expected {i + 1}")
        seg_type = _choice(_get(row, "type", where), SEGMENT_TYPES, "type", where)
        length_m = _num(row, "length_m", where)
        if length_m <= 0.0:
            raise ParamError(f"{where}: 'length_m' must be positive")
        radius_m = 0.0
        if seg_type == "corner":
            radius_m = _num(row, "radius_m", where)
            if radius_m <= 0.0:
                raise ParamError(f"{where}: 'radius_m' must be positive")
        sector = _get(row, "sector", where)
        if isinstance(sector, bool) or not isinstance(sector, int) or sector < 1:
            raise ParamError(f"{where}: 'sector' must be a positive integer")
        if segments and sector < segments[-1].sector:
            raise ParamError(f"{where}: 'sector' goes backwards")
        segments.append(
            TrackSegment(
                seq=seq,
                name=_get(row, "name", where),
                type=seg_type,
                sector=sector,
                length_m=length_m,
                radius_m=radius_m,
            )
        )
    return TrackModel(
        name=_get(doc, "name", str(path)),
        segments=tuple(segments),
        geometry_m=_geometry(doc, str(path)),
        elevation_m=_elevation(doc),
    )


def _elevation(doc: dict) -> tuple[float, ...] | None:
    """Heights from the third value of each outline point, or None unless every point has one."""
    geometry = doc.get("geometry")
    if geometry is None:
        return None
    points = geometry["points"]
    if any(len(p) < 3 or isinstance(p[2], bool) or not isinstance(p[2], (int, float)) for p in points):
        return None
    return tuple(float(p[2]) for p in points)


def _geometry(doc: dict, where: str) -> tuple[tuple[float, float], ...] | None:
    """The optional ``geometry.points`` outline, as (x, y) pairs in metres."""
    geometry = doc.get("geometry")
    if geometry is None:
        return None
    points = _get(geometry, "points", f"{where}: geometry")
    if not isinstance(points, list) or len(points) < 8:
        raise ParamError(f"{where}: geometry 'points' must be a list of at least 8 points")
    out = []
    for i, point in enumerate(points):
        if (
            not isinstance(point, (list, tuple))
            or len(point) < 2
            or any(isinstance(c, bool) or not isinstance(c, (int, float)) for c in point[:2])
        ):
            raise ParamError(f"{where}: geometry points[{i}] must be [x, y, ...] numbers")
        out.append((float(point[0]), float(point[1])))
    return tuple(out)


# ------------------------------------------------- environment and run setup


def default_environment(data: PhysicsData) -> Environment:
    """Desktop UI defaults for Weather and Surface (desktop/src/track_setup.h)."""
    return Environment(
        preset="Dry",
        air_temp_k=units.c_to_k(24.0),
        track_temp_k=units.c_to_k(38.0),
        relative_humidity=units.pct_to_frac(42.0),
        wind_speed_m_s=units.kmh_to_ms(12.0),
        rain_frac=0.0,
        grip_state=GRIP_STATES[1],
        roughness_frac=units.pct_to_frac(30.0),
        track_evolution=True,
        sea_level_pressure_pa=data.calibration.sea_level_pressure_pa,
    )


def default_solver_config() -> SolverConfig:
    """Desktop UI defaults for Simulation, with the middle solver resolution (2 m)."""
    return SolverConfig(
        ds_m=2.0,
        telemetry_spacing_m=5.0,
        laps=1,
        standing_start=False,
        start_fuel_kg=30.0,
    )
