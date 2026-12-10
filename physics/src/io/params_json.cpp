// JSON -> parameter structs. The only file in the library that touches
// nlohmann_json (integration plan section 2.1).

#include <cmath>
#include <fstream>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

#include "apex/physics/params.h"
#include "apex/physics/units.h"

namespace apex::physics {
namespace {

using nlohmann::json;
constexpr int kSchemaVersion = 1;
const char* const kWetStates[] = {"dry", "damp", "wet"};

json ReadJson(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw ParamError("cannot read " + path);
    std::stringstream buffer;
    buffer << in.rdbuf();
    json doc;
    try {
        doc = json::parse(buffer.str());
    } catch (const json::parse_error& e) {
        throw ParamError(path + ": invalid JSON (" + e.what() + ")");
    }
    if (!doc.is_object()) throw ParamError(path + ": top level must be a JSON object");
    const auto version = doc.find("schema_version");
    if (version == doc.end() || !version->is_number_integer() ||
        version->get<int>() != kSchemaVersion) {
        throw ParamError(path + ": schema_version must be " + std::to_string(kSchemaVersion));
    }
    return doc;
}

const json& Get(const json& obj, const std::string& key, const std::string& where) {
    if (!obj.is_object() || !obj.contains(key)) throw ParamError(where + ": missing '" + key + "'");
    return obj.at(key);
}

double Num(const json& obj, const std::string& key, const std::string& where) {
    const json& v = Get(obj, key, where);
    if (!v.is_number()) throw ParamError(where + ": '" + key + "' must be a number");
    return v.get<double>();
}

double Positive(const json& obj, const std::string& key, const std::string& where) {
    const double v = Num(obj, key, where);
    if (v <= 0.0) throw ParamError(where + ": '" + key + "' must be positive");
    return v;
}

double NonNegative(const json& obj, const std::string& key, const std::string& where) {
    const double v = Num(obj, key, where);
    if (v < 0.0) throw ParamError(where + ": '" + key + "' must not be negative");
    return v;
}

std::string Str(const json& obj, const std::string& key, const std::string& where) {
    const json& v = Get(obj, key, where);
    if (!v.is_string()) throw ParamError(where + ": '" + key + "' must be a string");
    return v.get<std::string>();
}

template <size_t N>
std::array<double, 3> Triple(const json& obj, const char* const (&keys)[N], const std::string& where) {
    static_assert(N == 3);
    if (!obj.is_object()) throw ParamError(where + ": must be an object");
    return {Positive(obj, keys[0], where), Positive(obj, keys[1], where), Positive(obj, keys[2], where)};
}

std::array<double, 3> Triple(const json& obj, const std::array<const char*, 3>& keys,
                             const std::string& where) {
    if (!obj.is_object()) throw ParamError(where + ": must be an object");
    return {Positive(obj, keys[0], where), Positive(obj, keys[1], where), Positive(obj, keys[2], where)};
}

template <typename T, typename Build>
std::map<std::string, T> ByName(const json& rows, Build build, const std::string& where) {
    if (!rows.is_array()) throw ParamError(where + ": must be a list");
    std::map<std::string, T> out;
    for (size_t i = 0; i < rows.size(); ++i) {
        T item = build(rows[i], where + "[" + std::to_string(i) + "]");
        if (out.count(item.name)) throw ParamError(where + ": duplicate name '" + item.name + "'");
        out.emplace(item.name, std::move(item));
    }
    return out;
}

template <typename T>
const T& Lookup(const std::map<std::string, T>& table, const std::string& name, const std::string& kind,
                const std::string& where) {
    const auto it = table.find(name);
    if (it == table.end()) {
        std::string known;
        for (const auto& [k, v] : table) known += (known.empty() ? "" : ", ") + k;
        throw ParamError(where + ": unknown " + kind + " '" + name + "' (known: " +
                         (known.empty() ? "none" : known) + ")");
    }
    return it->second;
}

// ------------------------------------------------------- parameter files

PowerUnit ParsePowerUnit(const json& row, const std::string& where) {
    PowerUnit pu;
    pu.name = Str(row, "name", where);
    pu.mass_kg = Num(row, "mass_kg", where);
    pu.max_omega_rad_s = units::RpmToRadS(Num(row, "max_rpm", where));
    const json& maps = Get(row, "power_map_scale", where);
    if (!maps.is_object() || maps.empty()) {
        throw ParamError(where + ": 'power_map_scale' must be a non-empty JSON object");
    }
    for (const auto& [name, value] : maps.items()) {
        const double scale = Positive(maps, name, where + ".power_map_scale");
        (void)value;
        pu.map_scales[name] = scale;
    }
    const json& points = Get(row, "torque_curve_rpm_nm", where);
    if (!points.is_array() || points.size() < 2) {
        throw ParamError(where + ": 'torque_curve_rpm_nm' needs at least two [rpm, N.m] pairs");
    }
    for (const json& p : points) {
        if (!p.is_array() || p.size() != 2 || !p[0].is_number() || !p[1].is_number()) {
            throw ParamError(where + ": 'torque_curve_rpm_nm' must be a list of [rpm, N.m] pairs");
        }
        pu.torque_curve.emplace_back(units::RpmToRadS(p[0].get<double>()), p[1].get<double>());
    }
    for (size_t i = 1; i < pu.torque_curve.size(); ++i) {
        if (pu.torque_curve[i].first <= pu.torque_curve[i - 1].first) {
            throw ParamError(where + ": 'torque_curve_rpm_nm' rpm values must increase");
        }
    }
    for (const auto& p : pu.torque_curve) {
        if (p.second <= 0.0) throw ParamError(where + ": 'torque_curve_rpm_nm' torques must be positive");
    }
    if (pu.torque_curve.back().first < pu.max_omega_rad_s * (1.0 - 1e-9)) {
        throw ParamError(where + ": 'torque_curve_rpm_nm' must reach max_rpm");
    }
    const json& ratios = Get(row, "gear_ratios", where);
    if (!ratios.is_array() || ratios.empty()) {
        throw ParamError(where + ": 'gear_ratios' must be a non-empty list of numbers");
    }
    for (const json& r : ratios) {
        if (!r.is_number()) throw ParamError(where + ": 'gear_ratios' must be a non-empty list of numbers");
        pu.gear_ratios.push_back(r.get<double>());
    }
    for (size_t i = 1; i < pu.gear_ratios.size(); ++i) {
        if (pu.gear_ratios[i] >= pu.gear_ratios[i - 1]) {
            throw ParamError(where + ": 'gear_ratios' must be positive and decreasing");
        }
    }
    if (pu.gear_ratios.back() <= 0.0) throw ParamError(where + ": 'gear_ratios' must be positive and decreasing");
    pu.driveline_efficiency = Num(row, "driveline_efficiency", where);
    pu.engine_inertia_kg_m2 = Num(row, "engine_inertia_kg_m2", where);
    pu.wheel_inertia_total_kg_m2 = Num(row, "wheel_inertia_total_kg_m2", where);
    return pu;
}

TireCompound ParseTire(const json& row, const std::string& where) {
    TireCompound t;
    t.name = Str(row, "name", where);
    t.short_name = Str(row, "short", where);
    t.mass_kg = Num(row, "mass_kg", where);
    t.peak_grip_coeff = Num(row, "peak_grip_coeff", where);
    t.optimal_temp_k = units::CToK(Num(row, "optimal_temp_c", where));
    t.wear_rate_per_m = Num(row, "wear_rate_per_km", where) / 1000.0;
    t.load_sensitivity = NonNegative(row, "tire_load_sensitivity_k", where);
    t.reference_load_n = Positive(row, "tire_reference_load_n", where);
    t.optimal_pressure_pa = units::GaugeToAbs(
        units::PsiToPa(Positive(row, "tire_pressure_optimal_psi", where)),
        units::kStandardSeaLevelPressurePa);
    t.pressure_loss_per_pa2 = NonNegative(row, "tire_pressure_loss_per_psi2", where) /
        std::pow(units::kPaPerPsi, 2.0);
    t.wet_grip_factors = Triple(Get(row, "wet_grip_factors", where), kWetStates,
                                where + ": wet_grip_factors");
    t.optimal_track_temp_k = units::CToK(Num(row, "optimal_track_temp_c", where));
    t.grip_loss_per_lap = NonNegative(row, "grip_loss_per_lap", where);
    return t;
}

Wing ParseWing(const json& row, const std::string& prefix, const std::string& where,
               bool ground_effect) {
    auto num = [&](const std::string& suffix) { return Num(row, prefix + "_" + suffix, where); };
    Wing w;
    w.area_m2 = num("area_m2");
    w.aspect_ratio = num("aspect_ratio");
    w.efficiency = num("efficiency");
    w.cd0 = num("cd0");
    w.zero_lift_angle_rad = units::DegToRad(num("zero_lift_angle_deg"));
    w.stall_angle_rad = units::DegToRad(num("stall_angle_deg"));
    w.lift_slope_per_rad = num("lift_slope_per_rad");
    w.ground_effect_gain = ground_effect ? num("ground_effect_gain") : 0.0;
    w.ref_height_m = ground_effect ? units::MmToM(num("ref_height_mm")) : 0.0;
    if (w.area_m2 < 0.0 || w.aspect_ratio <= 0.0 || !(w.efficiency > 0.0 && w.efficiency <= 1.0)) {
        throw ParamError(where + ": " + prefix +
                         " needs area >= 0, aspect ratio > 0 and 0 < efficiency <= 1");
    }
    if (w.stall_angle_rad <= w.zero_lift_angle_rad) {
        throw ParamError(where + ": " + prefix + "_stall_angle_deg must exceed the zero-lift angle");
    }
    return w;
}

Floor ParseFloor(const json& row, const std::string& where) {
    auto num = [&](const std::string& suffix) { return Num(row, "aero_floor_" + suffix, where); };
    Floor f;
    f.area_m2 = num("area_m2");
    f.cl_ref = num("cl_ref");
    f.cd0 = num("cd0");
    f.drag_k = num("drag_k");
    f.aero_balance_front = num("balance_front");
    f.ref_height_m = units::MmToM(num("ref_height_mm"));
    f.peak_height_m = units::MmToM(num("peak_height_mm"));
    f.stall_height_m = units::MmToM(num("stall_height_mm"));
    f.collapse_width_m = units::MmToM(num("collapse_width_mm"));
    f.ground_effect_gain = num("ground_effect_gain");
    f.ref_rake_rad = units::DegToRad(num("ref_rake_deg"));
    f.rake_gain_per_rad = num("rake_gain_per_rad");
    if (!(f.aero_balance_front >= 0.0 && f.aero_balance_front <= 1.0)) {
        throw ParamError(where + ": aero_floor_balance_front must be between 0 and 1");
    }
    if (!(0.0 <= f.stall_height_m && f.stall_height_m <= f.peak_height_m &&
          f.peak_height_m <= f.ref_height_m)) {
        throw ParamError(where + ": floor heights must satisfy 0 <= stall <= peak <= ref");
    }
    if (f.collapse_width_m <= 0.0 || f.area_m2 < 0.0) {
        throw ParamError(where + ": aero_floor_collapse_width_mm must be positive and the area not negative");
    }
    return f;
}

AeroPackage ParseAero(const json& row, const std::string& where) {
    AeroPackage p;
    p.name = Str(row, "name", where);
    p.mass_kg = Num(row, "mass_kg", where);
    p.front_wing = ParseWing(row, "aero_front_wing", where, true);
    p.rear_wing = ParseWing(row, "aero_rear_wing", where, false);
    p.floor = ParseFloor(row, where);
    p.body_drag_area_m2 = Num(row, "aero_body_drag_area_m2", where);
    return p;
}

Chassis ParseChassis(const json& row, const std::string& where) {
    Chassis c;
    c.name = Str(row, "name", where);
    c.mass_kg = Num(row, "mass_kg", where);
    c.driver_mass_kg = Num(row, "driver_mass_kg", where);
    c.wheelbase_m = Num(row, "wheelbase_m", where);
    c.cg_height_m = Num(row, "cg_height_m", where);
    c.tire_radius_m = Num(row, "tire_radius_m", where);
    c.front_ride_stiffness_n_per_m = Positive(row, "front_ride_stiffness_n_per_m", where);
    c.rear_ride_stiffness_n_per_m = Positive(row, "rear_ride_stiffness_n_per_m", where);
    const json& pos = Get(row, "position_frac", where);
    const std::string pw = where + ".position_frac";
    c.position_frac.base = Num(pos, "base", pw);
    c.position_frac.driver = Num(pos, "driver", pw);
    c.position_frac.engine = Num(pos, "engine", pw);
    c.position_frac.tires = Num(pos, "tires", pw);
    c.position_frac.brakes = Num(pos, "brakes", pw);
    c.position_frac.aero = Num(pos, "aero", pw);
    c.position_frac.fuel = Num(pos, "fuel", pw);
    c.position_frac.mandatory_ballast = Num(pos, "mandatory_ballast", pw);
    return c;
}

BrakeSet ParseBrakes(const json& row, const std::string& where) {
    return BrakeSet{Str(row, "name", where), Num(row, "mass_kg", where)};
}

RegulationEra ParseEra(const json& row, const std::string& where) {
    static const std::set<std::string> kSeverities{"hard", "warn", "info"};
    RegulationEra era;
    era.name = Str(row, "name", where);
    era.is_sandbox = Get(row, "is_sandbox", where).get<bool>();
    era.source = row.value("source", "");
    const json& rules = Get(row, "rules", where);
    for (size_t i = 0; i < rules.size(); ++i) {
        const std::string rw = where + ".rules[" + std::to_string(i) + "]";
        RegulationRule r;
        r.key = Str(rules[i], "rule_key", rw);
        if (era.rules.count(r.key)) throw ParamError(where + ": duplicate rule '" + r.key + "'");
        const json& value = Get(rules[i], "value", rw);
        if (value.is_number()) {
            r.is_number = true;
            r.number = value.get<double>();
        } else {
            r.text = value.dump();
        }
        r.unit = Str(rules[i], "unit", rw);
        r.severity = Str(rules[i], "severity", rw);
        if (!kSeverities.count(r.severity)) throw ParamError(rw + ": unknown severity '" + r.severity + "'");
        r.source_article = Str(rules[i], "source_article", rw);
        era.rules.emplace(r.key, r);
    }
    return era;
}

ConditionsCalibration ParseConditions(const json& obj, const std::string& where) {
    const json& rain = Get(obj, "rain", where);
    const json& temp = Get(obj, "track_temperature", where);
    const json& rough = Get(obj, "roughness", where);
    const json& evo = Get(obj, "track_evolution", where);
    const json& cooling = Get(obj, "brake_cooling", where);
    const json& tt = Get(obj, "tire_temperature_channel", where);
    const double damp = Positive(rain, "damp_rain_pct", where + ": rain");
    const double wet = Positive(rain, "wet_rain_pct", where + ": rain");
    if (!(damp < wet && wet < 100.0)) {
        throw ParamError(where + ": rain needs 0 < damp_rain_pct < wet_rain_pct < 100");
    }
    ConditionsCalibration c;
    c.damp_rain_frac = units::PctToFrac(damp);
    c.wet_rain_frac = units::PctToFrac(wet);
    c.standing_water_factor = Positive(rain, "standing_water_factor", where + ": rain");
    c.track_temp_loss_per_k2 = NonNegative(temp, "grip_loss_per_k2", where + ": track_temperature");
    c.track_temp_min_factor = Positive(temp, "min_factor", where + ": track_temperature");
    c.grip_state_factors = Triple(Get(obj, "grip_state_factors", where), kGripStates,
                                  where + ": grip_state_factors");
    c.roughness_grip_loss = NonNegative(rough, "grip_loss_at_100_pct", where + ": roughness");
    c.roughness_floor_loss = NonNegative(rough, "floor_loss_at_100_pct", where + ": roughness");
    c.evolution_gain_per_lap = NonNegative(evo, "grip_gain_per_lap", where + ": track_evolution");
    c.evolution_max_gain = NonNegative(evo, "max_gain", where + ": track_evolution");
    c.brake_cooling_drag_factors = Triple(Get(cooling, "drag_factors", where + ": brake_cooling"),
                                          kBrakeCooling, where + ": brake_cooling.drag_factors");
    c.brake_cooling_brake_factors = Triple(Get(cooling, "brake_force_factors", where + ": brake_cooling"),
                                           kBrakeCooling, where + ": brake_cooling.brake_force_factors");
    c.fuel_burn_kg_per_m = NonNegative(obj, "fuel_burn_kg_per_km", where) / 1000.0;
    c.wind_from_rad = units::DegToRad(Num(obj, "wind_from_deg", where));
    const std::string tw = where + ": tire_temperature_channel";
    c.tire_temp_k_per_g = Num(tt, "rise_k_per_g", tw);
    c.tire_temp_reference_g = Num(tt, "reference_g", tw);
    c.tire_temp_track_coupling = Num(tt, "track_coupling", tw);
    c.tire_temp_rain_cooling_k = Num(tt, "rain_cooling_k", tw);
    return c;
}

std::string Choice(const std::string& value, const std::set<std::string>& options,
                   const std::string& key, const std::string& where) {
    if (!options.count(value)) {
        std::string list;
        for (const auto& o : options) list += (list.empty() ? "" : ", ") + o;
        throw ParamError(where + ": '" + key + "' is '" + value + "', expected one of " + list);
    }
    return value;
}

std::string JoinPath(const std::string& dir, const std::string& file) {
    if (dir.empty()) return file;
    const char last = dir.back();
    return (last == '/' || last == '\\') ? dir + file : dir + "/" + file;
}

}  // namespace

// ------------------------------------------------------------------ public

PhysicsData LoadPhysicsData(const std::string& data_dir) {
    auto table_doc = [&](const std::string& file) { return ReadJson(JoinPath(data_dir, file)); };
    PhysicsData d;
    {
        const std::string p = JoinPath(data_dir, "power_units.json");
        d.power_units = ByName<PowerUnit>(Get(table_doc("power_units.json"), "power_units", p),
                                          ParsePowerUnit, p + ": power_units");
    }
    {
        const std::string p = JoinPath(data_dir, "tire_compounds.json");
        d.tire_compounds = ByName<TireCompound>(Get(table_doc("tire_compounds.json"), "compounds", p),
                                                ParseTire, p + ": compounds");
    }
    {
        const std::string p = JoinPath(data_dir, "aero_packages.json");
        d.aero_packages = ByName<AeroPackage>(Get(table_doc("aero_packages.json"), "aero_packages", p),
                                              ParseAero, p + ": aero_packages");
    }
    {
        const std::string p = JoinPath(data_dir, "chassis.json");
        const json doc = table_doc("chassis.json");
        d.chassis = ByName<Chassis>(Get(doc, "chassis", p), ParseChassis, p + ": chassis");
        d.brake_sets = ByName<BrakeSet>(Get(doc, "brake_sets", p), ParseBrakes, p + ": brake_sets");
    }
    {
        const std::string p = JoinPath(data_dir, "regulation_eras.json");
        const json doc = table_doc("regulation_eras.json");
        d.eras = ByName<RegulationEra>(Get(doc, "eras", p), ParseEra, p + ": eras");
        d.default_era = Lookup(d.eras, Str(doc, "default_era", p), "regulation era",
                               p + ": default_era").name;
    }
    {
        const std::string p = JoinPath(data_dir, "calibration.json");
        const json doc = table_doc("calibration.json");
        const json& rolling = Get(doc, "rolling_resistance", p);
        d.calibration.sea_level_pressure_pa = Num(doc, "sea_level_pressure_pa", p);
        d.calibration.c_rr0 = Num(rolling, "c0", p + ": rolling_resistance");
        d.calibration.c_rr2_s2_per_m2 = Num(rolling, "c2_s2_per_m2", p + ": rolling_resistance");
        d.calibration.conditions = ParseConditions(Get(doc, "conditions", p), p + ": conditions");
    }
    return d;
}

CarSetup MakeSetup(const SetupValues& s, const PowerUnit& power_unit, const std::string& where) {
    std::set<std::string> maps;
    for (const auto& [name, scale] : power_unit.map_scales) maps.insert(name);
    CarSetup c;
    c.front_wing_rad = units::DegToRad(s.front_wing_angle_deg);
    c.rear_wing_rad = units::DegToRad(s.rear_wing_angle_deg);
    c.front_ride_height_m = units::MmToM(s.front_ride_height_mm);
    c.rear_ride_height_m = units::MmToM(s.rear_ride_height_mm);
    c.pressure_front_pa = units::PsiToPa(s.tire_pressure_front_psi);
    c.pressure_rear_pa = units::PsiToPa(s.tire_pressure_rear_psi);
    c.power_map = Choice(s.power_map, maps, "power_map", where);
    c.final_drive = s.final_drive;
    c.shift_omega_rad_s = units::RpmToRadS(s.shift_rpm);
    c.ballast_kg = s.ballast_kg;
    c.ballast_front_frac = units::PctToFrac(s.ballast_front_pct);
    c.brake_bias_front = units::PctToFrac(s.brake_bias_front_pct);
    c.brake_cooling = Choice(s.brake_cooling, {kBrakeCooling.begin(), kBrakeCooling.end()},
                             "brake_cooling", where);
    return c;
}

CarParams MakeCar(const PhysicsData& data, const std::string& name, const SetupValues& setup,
                  const std::string& power_unit, const std::string& tire, const std::string& aero,
                  const std::string& chassis, const std::string& brakes, const std::string& era) {
    CarParams car;
    car.name = name;
    car.power_unit = Lookup(data.power_units, power_unit, "engine", "car");
    car.setup = MakeSetup(setup, car.power_unit);
    car.tire = Lookup(data.tire_compounds, tire, "tire", "car");
    car.aero = Lookup(data.aero_packages, aero, "aero", "car");
    car.chassis = Lookup(data.chassis, chassis, "chassis", "car");
    car.brakes = Lookup(data.brake_sets, brakes, "brakes", "car");
    car.era = Lookup(data.eras, era, "regulation era", "car");
    return car;
}

CarParams LoadCar(const std::string& path, const PhysicsData& data) {
    const json doc = ReadJson(path);
    const json& components = Get(doc, "components", path);
    auto component = [&](const std::string& category) {
        return Str(Get(components, category, path + ": components"), "name",
                   path + ": components." + category);
    };

    SetupValues s;
    const std::string where = path + ": setup";
    if (doc.contains("setup")) {
        const json& raw = doc.at("setup");
        static const std::set<std::string> kKnown{
            "front_wing_angle_deg", "rear_wing_angle_deg", "front_ride_height_mm",
            "rear_ride_height_mm", "tire_pressure_front_psi", "tire_pressure_rear_psi",
            "power_map", "final_drive", "shift_rpm", "ballast_kg", "ballast_front_pct",
            "brake_bias_front_pct", "brake_cooling", "floor_load_pct" /* ignored */};
        for (const auto& [key, value] : raw.items()) {
            (void)value;
            if (!kKnown.count(key)) throw ParamError(where + ": unknown setting(s) " + key);
        }
        auto num = [&](const char* key, double* out) {
            if (raw.contains(key)) *out = Num(raw, key, where);
        };
        num("front_wing_angle_deg", &s.front_wing_angle_deg);
        num("rear_wing_angle_deg", &s.rear_wing_angle_deg);
        num("front_ride_height_mm", &s.front_ride_height_mm);
        num("rear_ride_height_mm", &s.rear_ride_height_mm);
        num("tire_pressure_front_psi", &s.tire_pressure_front_psi);
        num("tire_pressure_rear_psi", &s.tire_pressure_rear_psi);
        num("final_drive", &s.final_drive);
        num("shift_rpm", &s.shift_rpm);
        num("ballast_kg", &s.ballast_kg);
        num("ballast_front_pct", &s.ballast_front_pct);
        num("brake_bias_front_pct", &s.brake_bias_front_pct);
        if (raw.contains("power_map")) s.power_map = Str(raw, "power_map", where);
        if (raw.contains("brake_cooling")) s.brake_cooling = Str(raw, "brake_cooling", where);
    }

    CarParams car;
    car.name = Str(doc, "name", path);
    car.power_unit = Lookup(data.power_units, component("engine"), "engine", path + ": components.engine");
    car.setup = MakeSetup(s, car.power_unit, where);
    car.tire = Lookup(data.tire_compounds, component("tire"), "tire", path + ": components.tire");
    car.aero = Lookup(data.aero_packages, component("aero"), "aero", path + ": components.aero");
    car.chassis = Lookup(data.chassis, component("chassis"), "chassis", path + ": components.chassis");
    car.brakes = Lookup(data.brake_sets, component("brakes"), "brakes", path + ": components.brakes");
    car.era = Lookup(data.eras, Str(doc, "regulation", path), "regulation era", path);
    return car;
}

TrackModel LoadTrack(const std::string& path) {
    static const std::set<std::string> kTypes{"straight", "braking", "corner"};
    const json doc = ReadJson(path);
    const json& rows = Get(doc, "segments", path);
    if (!rows.is_array() || rows.empty()) throw ParamError(path + ": track has no segments");

    TrackModel track;
    track.name = Str(doc, "name", path);
    for (size_t i = 0; i < rows.size(); ++i) {
        const std::string where = path + ": segments[" + std::to_string(i) + "]";
        const json& row = rows[i];
        TrackSegment seg;
        const json& seq = Get(row, "seq", where);
        if (!seq.is_number_integer() || seq.get<int>() != static_cast<int>(i) + 1) {
            throw ParamError(where + ": 'seq' must be " + std::to_string(i + 1));
        }
        seg.seq = seq.get<int>();
        seg.type = Choice(Str(row, "type", where), kTypes, "type", where);
        seg.length_m = Num(row, "length_m", where);
        if (seg.length_m <= 0.0) throw ParamError(where + ": 'length_m' must be positive");
        if (seg.type == "corner") {
            seg.radius_m = Num(row, "radius_m", where);
            if (seg.radius_m <= 0.0) throw ParamError(where + ": 'radius_m' must be positive");
        }
        const json& sector = Get(row, "sector", where);
        if (!sector.is_number_integer() || sector.get<int>() < 1) {
            throw ParamError(where + ": 'sector' must be a positive integer");
        }
        seg.sector = sector.get<int>();
        if (!track.segments.empty() && seg.sector < track.segments.back().sector) {
            throw ParamError(where + ": 'sector' goes backwards");
        }
        seg.name = Str(row, "name", where);
        track.segments.push_back(seg);
    }

    if (doc.contains("geometry") && !doc.at("geometry").is_null()) {
        const json& points = Get(doc.at("geometry"), "points", path + ": geometry");
        if (!points.is_array() || points.size() < 8) {
            throw ParamError(path + ": geometry 'points' must be a list of at least 8 points");
        }
        bool all_heights = true;
        for (size_t i = 0; i < points.size(); ++i) {
            const json& p = points[i];
            if (!p.is_array() || p.size() < 2 || !p[0].is_number() || !p[1].is_number()) {
                throw ParamError(path + ": geometry points[" + std::to_string(i) + "] must be [x, y, ...] numbers");
            }
            track.geometry_m.emplace_back(p[0].get<double>(), p[1].get<double>());
            if (p.size() < 3 || !p[2].is_number()) all_heights = false;
        }
        if (all_heights) {
            for (const json& p : points) track.elevation_m.push_back(p[2].get<double>());
        }
    }
    return track;
}

Environment DefaultEnvironment(const PhysicsData& data) {
    Environment e;
    e.preset = "Dry";
    e.air_temp_k = units::CToK(24.0);
    e.track_temp_k = units::CToK(38.0);
    e.relative_humidity = units::PctToFrac(42.0);
    e.wind_speed_m_s = units::KmhToMs(12.0);
    e.rain_frac = 0.0;
    e.grip_state = kGripStates[1];
    e.roughness_frac = units::PctToFrac(30.0);
    e.track_evolution = true;
    e.sea_level_pressure_pa = data.calibration.sea_level_pressure_pa;
    return e;
}

SolverConfig DefaultSolverConfig() {
    SolverConfig c;
    c.ds_m = 2.0;
    c.telemetry_spacing_m = 5.0;
    c.laps = 1;
    c.standing_start = false;
    c.start_fuel_kg = 30.0;
    return c;
}

}  // namespace apex::physics
