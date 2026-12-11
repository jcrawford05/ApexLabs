#include "storage.h"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <system_error>

#include "apex_db.h"

namespace storage {

namespace {

// Part names for components the Vehicle struct doesn't name itself.
constexpr const char* kChassisName = "Standard Monocoque";

float Num(const json& j, const char* key, float fallback) {
    if (j.is_object() && j.contains(key) && j[key].is_number()) {
        return j[key].get<float>();
    }
    return fallback;
}

std::string Str(const json& j, const char* key, const std::string& fallback) {
    if (j.is_object() && j.contains(key) && j[key].is_string()) {
        return j[key].get<std::string>();
    }
    return fallback;
}

json Floats(const std::vector<float>& values) {
    json out = json::array();
    for (float v : values) {
        out.push_back(v);
    }
    return out;
}

std::vector<float> FloatList(const json& j, const char* key) {
    std::vector<float> out;
    if (!j.is_object() || !j.contains(key) || !j[key].is_array()) {
        return out;
    }
    out.reserve(j[key].size());
    for (const json& v : j[key]) {
        out.push_back(v.is_number() ? v.get<float>() : 0.0F);
    }
    return out;
}

const char* SegmentTypeKey(SegmentType type) {
    switch (type) {
        case SegmentType::Straight:
            return "straight";
        case SegmentType::Braking:
            return "braking";
        case SegmentType::Corner:
            return "corner";
    }
    return "straight";
}

SegmentType SegmentTypeFromKey(const std::string& key) {
    if (key == "corner") {
        return SegmentType::Corner;
    }
    if (key == "braking") {
        return SegmentType::Braking;
    }
    return SegmentType::Straight;
}

}  // namespace

bool IsSampleEngine(const std::string& engine_version) {
    return engine_version.rfind("sample", 0) == 0;
}

// ---- Cars --------------------------------------------------------------------

json VehicleToJson(const Vehicle& v, const std::string& regulation) {
    const TireCompound& tire = v.SelectedTire();
    return {
        {"schema_version", 1},
        {"name", v.name},
        {"regulation", regulation},
        {"setup",
         {
             {"front_wing_angle_deg", v.front_wing_deg},
             {"rear_wing_angle_deg", v.rear_wing_deg},
             {"front_ride_height_mm", v.front_ride_height_mm},
             {"rear_ride_height_mm", v.rear_ride_height_mm},
             {"floor_load_pct", v.FloorLoadPct()},
             {"ballast_kg", v.ballast_kg},
             {"ballast_front_pct", v.ballast_front_pct},
             {"tire_pressure_front_psi", v.pressure_front_psi},
             {"tire_pressure_rear_psi", v.pressure_rear_psi},
             {"power_map", v.power_map},
             {"final_drive_ratio", v.final_drive},
             {"shift_rpm", v.shift_rpm},
             {"brake_bias_front_pct", v.brake_bias_front_pct},
             {"brake_cooling", v.brake_cooling},
         }},
        {"components",
         {
             {"aero",
              {{"name", v.aero_name},
               {"mass_kg", v.aero_mass_kg},
               {"properties", {{"drag_area_m2", v.drag_area_m2}}}}},
             {"engine",
              {{"name", v.engine_name},
               {"mass_kg", v.engine_mass_kg},
               {"properties",
                {{"peak_power_kw", v.engine_peak_kw},
                 {"max_rpm", v.engine_max_rpm}}}}},
             {"tire", {{"name", tire.name}, {"mass_kg", tire.mass_kg}}},
             {"chassis",
              {{"name", kChassisName},
               {"mass_kg", v.chassis_mass_kg},
               {"properties",
                {{"wheelbase_m", v.wheelbase_m}, {"cg_height_m", v.cg_height_m}}}}},
             {"brakes",
              {{"name", v.brakes_name},
               {"mass_kg", v.brakes_mass_kg},
               {"properties", {{"max_decel_g", v.brakes_max_decel_g}}}}},
         }},
    };
}

Vehicle VehicleFromJson(const json& car) {
    Vehicle v;
    v.name = Str(car, "name", v.name);
    const json setup = car.value("setup", json::object());
    v.front_wing_deg = Num(setup, "front_wing_angle_deg", v.front_wing_deg);
    v.rear_wing_deg = Num(setup, "rear_wing_angle_deg", v.rear_wing_deg);
    v.front_ride_height_mm = Num(setup, "front_ride_height_mm", v.front_ride_height_mm);
    v.rear_ride_height_mm = Num(setup, "rear_ride_height_mm", v.rear_ride_height_mm);
    // floor_load_pct is derived from wings / ride heights; ignore any stored value.
    v.ballast_kg = Num(setup, "ballast_kg", v.ballast_kg);
    v.ballast_front_pct = Num(setup, "ballast_front_pct", v.ballast_front_pct);
    v.pressure_front_psi = Num(setup, "tire_pressure_front_psi", v.pressure_front_psi);
    v.pressure_rear_psi = Num(setup, "tire_pressure_rear_psi", v.pressure_rear_psi);
    v.power_map = Str(setup, "power_map", v.power_map);
    v.final_drive = Num(setup, "final_drive_ratio", v.final_drive);
    v.shift_rpm = Num(setup, "shift_rpm", v.shift_rpm);
    v.brake_bias_front_pct = Num(setup, "brake_bias_front_pct", v.brake_bias_front_pct);
    v.brake_cooling = Str(setup, "brake_cooling", v.brake_cooling);

    const json parts = car.value("components", json::object());
    const json aero = parts.value("aero", json::object());
    const json engine = parts.value("engine", json::object());
    const json tire = parts.value("tire", json::object());
    const json chassis = parts.value("chassis", json::object());
    const json brakes = parts.value("brakes", json::object());
    const json no_props = json::object();

    v.aero_name = Str(aero, "name", v.aero_name);
    v.aero_mass_kg = Num(aero, "mass_kg", v.aero_mass_kg);
    v.drag_area_m2 = Num(aero.value("properties", no_props), "drag_area_m2", v.drag_area_m2);

    v.engine_name = Str(engine, "name", v.engine_name);
    v.engine_mass_kg = Num(engine, "mass_kg", v.engine_mass_kg);
    v.engine_peak_kw = Num(engine.value("properties", no_props), "peak_power_kw", v.engine_peak_kw);
    v.engine_max_rpm = Num(engine.value("properties", no_props), "max_rpm", v.engine_max_rpm);

    const std::string tire_name = Str(tire, "name", "");
    for (int i = 0; i < TireCatalogCount(); ++i) {
        if (tire_name == TireAt(i).name) {
            v.compound = i;
        }
    }

    v.chassis_mass_kg = Num(chassis, "mass_kg", v.chassis_mass_kg);
    v.wheelbase_m = Num(chassis.value("properties", no_props), "wheelbase_m", v.wheelbase_m);
    v.cg_height_m = Num(chassis.value("properties", no_props), "cg_height_m", v.cg_height_m);

    v.brakes_name = Str(brakes, "name", v.brakes_name);
    v.brakes_mass_kg = Num(brakes, "mass_kg", v.brakes_mass_kg);
    v.brakes_max_decel_g =
        Num(brakes.value("properties", no_props), "max_decel_g", v.brakes_max_decel_g);
    return v;
}

// ---- Track Setup conditions --------------------------------------------------

WeatherPreset WeatherPresetFromName(const std::string& name) {
    if (name == "Overcast") {
        return WeatherPreset::Overcast;
    }
    if (name == "Light rain" || name == "Light Rain" || name == "light_rain") {
        return WeatherPreset::LightRain;
    }
    if (name == "Wet" || name == "wet") {
        return WeatherPreset::Wet;
    }
    return WeatherPreset::Dry;
}

json WeatherToJson(const Weather& weather) {
    return {
        {"preset", WeatherPresetName(weather.preset)},
        {"air_c", weather.air_c},
        {"track_c", weather.track_c},
        {"humidity_pct", weather.humidity_pct},
        {"wind_kmh", weather.wind_kmh},
        {"rain_pct", weather.rain_pct},
    };
}

Weather WeatherFromJson(const json& weather) {
    Weather out;
    out.preset = WeatherPresetFromName(Str(weather, "preset", "Dry"));
    out.air_c = Num(weather, "air_c", out.air_c);
    out.track_c = Num(weather, "track_c", out.track_c);
    out.humidity_pct = Num(weather, "humidity_pct", out.humidity_pct);
    out.wind_kmh = Num(weather, "wind_kmh", out.wind_kmh);
    out.rain_pct = Num(weather, "rain_pct", out.rain_pct);
    return out;
}

json SurfaceToJson(const SurfaceSettings& surface) {
    return {
        {"grip_state", surface.grip_state},
        {"roughness_pct", surface.roughness_pct},
        {"track_evolution", surface.track_evolution},
    };
}

SurfaceSettings SurfaceFromJson(const json& surface) {
    SurfaceSettings out;
    out.grip_state = static_cast<int>(Num(surface, "grip_state", static_cast<float>(out.grip_state)));
    out.roughness_pct = Num(surface, "roughness_pct", out.roughness_pct);
    if (surface.contains("track_evolution") && surface["track_evolution"].is_boolean()) {
        out.track_evolution = surface["track_evolution"].get<bool>();
    }
    return out;
}

json SimulationToJson(const SimulationSettings& sim) {
    return {
        {"laps", sim.laps},
        {"start", sim.start},
        {"fuel_kg", sim.fuel_kg},
    };
}

SimulationSettings SimulationFromJson(const json& sim) {
    SimulationSettings out;
    out.laps = static_cast<int>(Num(sim, "laps", static_cast<float>(out.laps)));
    out.start = static_cast<int>(Num(sim, "start", static_cast<float>(out.start)));
    out.fuel_kg = Num(sim, "fuel_kg", out.fuel_kg);
    return out;
}

json TrackSetupToJson(
    const std::string& name,
    const Track& track,
    const Weather& weather,
    const SurfaceSettings& surface,
    const SimulationSettings& sim) {
    return {
        {"schema_version", 1},
        {"name", name},
        {"course", track.name},
        {"track", track.name},
        {"weather", WeatherToJson(weather)},
        {"surface", SurfaceToJson(surface)},
        {"simulation", SimulationToJson(sim)},
    };
}

std::string UniqueName(
    const std::string& desired,
    const std::function<bool(const std::string&)>& taken) {
    std::string base = desired;
    while (!base.empty() && (base.back() == ' ' || base.back() == '\t')) {
        base.pop_back();
    }
    size_t start = 0;
    while (start < base.size() && (base[start] == ' ' || base[start] == '\t')) {
        ++start;
    }
    base = base.substr(start);
    if (base.empty()) {
        base = "Untitled";
    }
    if (!taken(base)) {
        return base;
    }
    for (int n = 2; n < 10000; ++n) {
        const std::string candidate = base + " " + std::to_string(n);
        if (!taken(candidate)) {
            return candidate;
        }
    }
    return base + " copy";
}

// ---- Tracks ------------------------------------------------------------------

json TrackToJson(const Track& track) {
    json segments = json::array();
    for (const Segment& s : track.segments) {
        json seg = {
            {"seq", s.seq},
            {"name", s.name},
            {"type", SegmentTypeKey(s.type)},
            {"sector", s.sector},
            {"length_m", s.length_m},
        };
        if (s.type == SegmentType::Corner) {
            seg["radius_m"] = s.radius_m;
            if (!s.direction.empty()) {
                seg["direction"] = s.direction;
            }
        }
        if (s.has_elevation) {
            seg["elevation_start_m"] = s.elevation_start_m;
            seg["elevation_end_m"] = s.elevation_end_m;
        }
        segments.push_back(seg);
    }
    json out = {
        {"schema_version", 1},
        {"name", track.name},
        {"country", track.country.empty() ? json() : json(track.country)},
        {"openf1_circuit_key",
         track.openf1_circuit_key >= 0 ? json(track.openf1_circuit_key) : json()},
        {"segments", segments},
    };
    if (!track.source.empty()) {
        out["source"] = track.source;
    }
    if (!track.geometry.empty()) {
        json points = json::array();
        for (const TrackPoint& p : track.geometry) {
            if (std::isfinite(p.z)) {
                points.push_back({p.x, p.y, p.z});
            } else {
                points.push_back({p.x, p.y});
            }
        }
        out["geometry"] = {{"step_m", track.geometry_step_m}, {"points", points}};
    }
    const ReferenceLap& ref = track.reference;
    if (ref.lap_time_s > 0.0F) {
        json trace = json::array();
        for (const ReferenceLap::Sample& t : ref.telemetry) {
            trace.push_back({
                {"distance_m", t.distance_m},
                {"speed_kmh", t.speed_kmh},
                {"throttle_pct", t.throttle_pct},
                {"brake", t.brake ? 1 : 0},
                {"gear", t.gear},
            });
        }
        out["reference_lap"] = {
            {"source", ref.source},
            {"driver_number", ref.driver_number},
            {"lap_time_s", ref.lap_time_s},
            {"sector_times_s",
             {ref.sector_times_s[0], ref.sector_times_s[1], ref.sector_times_s[2]}},
            {"section_times_s", ref.section_times_s},
            {"telemetry", trace},
        };
    }
    return out;
}

Track TrackFromJson(const json& course) {
    Track track;
    track.name = Str(course, "name", track.name);
    track.segments.clear();
    for (const json& s : course.value("segments", json::array())) {
        Segment seg;
        seg.seq = s.value("seq", static_cast<int>(track.segments.size()) + 1);
        seg.name = Str(s, "name", "");
        seg.type = SegmentTypeFromKey(Str(s, "type", "straight"));
        seg.sector = s.value("sector", 1);
        seg.length_m = Num(s, "length_m", 0.0F);
        seg.radius_m = Num(s, "radius_m", 0.0F);
        seg.direction = Str(s, "direction", "");
        seg.has_elevation = s.contains("elevation_start_m") &&
            s["elevation_start_m"].is_number();
        seg.elevation_start_m = Num(s, "elevation_start_m", 0.0F);
        seg.elevation_end_m = Num(s, "elevation_end_m", seg.elevation_start_m);
        track.segments.push_back(seg);
    }
    track.country = Str(course, "country", "");
    track.source = Str(course, "source", "");
    track.openf1_circuit_key =
        course.contains("openf1_circuit_key") && course["openf1_circuit_key"].is_number()
        ? course["openf1_circuit_key"].get<int>()
        : -1;

    const json geometry = course.value("geometry", json::object());
    if (geometry.is_object()) {
        track.geometry_step_m = Num(geometry, "step_m", 0.0F);
        for (const json& p : geometry.value("points", json::array())) {
            if (p.is_array() && p.size() >= 2 && p[0].is_number() && p[1].is_number()) {
                TrackPoint point;
                point.x = p[0].get<float>();
                point.y = p[1].get<float>();
                // Keep missing elevations distinct from measured zero heights.
                point.z = p.size() > 2 && p[2].is_number()
                    ? p[2].get<float>()
                    : std::numeric_limits<float>::quiet_NaN();
                track.geometry.push_back(point);
            }
        }
    }

    const json ref = course.value("reference_lap", json::object());
    if (ref.is_object() && ref.contains("lap_time_s")) {
        ReferenceLap& lap = track.reference;
        lap.source = Str(ref, "source", "");
        lap.driver_number = ref.value("driver_number", 0);
        lap.lap_time_s = Num(ref, "lap_time_s", 0.0F);
        const json sectors = ref.value("sector_times_s", json::array());
        for (size_t i = 0; i < 3 && i < sectors.size(); ++i) {
            lap.sector_times_s[i] = sectors[i].is_number() ? sectors[i].get<float>() : 0.0F;
        }
        for (const json& t : ref.value("section_times_s", json::array())) {
            lap.section_times_s.push_back(t.is_number() ? t.get<float>() : 0.0F);
        }
        for (const json& t : ref.value("telemetry", json::array())) {
            ReferenceLap::Sample sample;
            sample.distance_m = Num(t, "distance_m", 0.0F);
            sample.speed_kmh = Num(t, "speed_kmh", 0.0F);
            sample.throttle_pct = Num(t, "throttle_pct", 0.0F);
            sample.brake = Num(t, "brake", 0.0F) > 0.0F;
            sample.gear = static_cast<int>(Num(t, "gear", 0.0F));
            lap.telemetry.push_back(sample);
        }
    }
    return track;
}

bool SameSegments(const Track& a, const Track& b) {
    if (a.segments.size() != b.segments.size()) {
        return false;
    }
    for (size_t i = 0; i < a.segments.size(); ++i) {
        const Segment& x = a.segments[i];
        const Segment& y = b.segments[i];
        if (x.seq != y.seq || x.name != y.name || x.type != y.type ||
            x.sector != y.sector || std::abs(x.length_m - y.length_m) > 0.01F ||
            (x.type == SegmentType::Corner &&
             std::abs(x.radius_m - y.radius_m) > 0.01F)) {
            return false;
        }
    }
    return true;
}

// ---- Runs --------------------------------------------------------------------

json RunToJson(const RunResult& run, bool include_telemetry) {
    json sections = json::array();
    for (const SectionResult& s : run.sections) {
        json effects = json::array();
        for (const Effect& e : s.effects) {
            effects.push_back({
                {"setting", e.setting},
                {"value", e.value},
                {"description", e.description},
                {"seconds", e.seconds},
            });
        }
        sections.push_back({
            {"seq", s.seq},
            {"time_s", s.time_s},
            {"delta_s", s.delta_s},
            {"min_speed_kmh", s.min_speed_kmh},
            {"peak_brake_g", s.peak_brake_g},
            {"effects", effects},
            {"other_effects_s", s.other_effects_s},
            {"tradeoff", s.tradeoff.empty() ? json() : json(s.tradeoff)},
        });
    }
    json out = {
        {"schema_version", 1},
        {"sample_data", run.sample_data},
        {"run_id", run.run_id},
        {"reference_run_id", run.reference_run_id},
        {"vehicle", run.vehicle_name},
        {"track", run.track_name},
        {"engine_version", run.engine_version},
        {"display_name", run.display_name},
        {"is_user_saved", run.user_saved},
        {"track_setup_name", run.track_setup_name},
        {"weather",
         {{"preset", run.weather_preset}, {"air_c", run.air_c}, {"track_c", run.track_c}}},
        {"lap_time_s", run.lap_time_s},
        {"lap_delta_s", run.lap_delta_s},
        {"top_speed_kmh", run.top_speed_kmh},
        {"top_speed_at_m", run.top_speed_at_m},
        {"top_speed_note", run.top_speed_note},
        {"sector_times_s",
         {run.sector_times_s[0], run.sector_times_s[1], run.sector_times_s[2]}},
        {"sector_deltas_s",
         {run.sector_deltas_s[0], run.sector_deltas_s[1], run.sector_deltas_s[2]}},
        {"sections", sections},
    };
    const Telemetry& t = run.telemetry;
    if (include_telemetry && !t.speed_kmh.empty()) {
        out["telemetry"] = {
            {"spacing_m", t.spacing_m},
            {"speed_kmh", Floats(t.speed_kmh)},
            {"throttle_pct", Floats(t.throttle_pct)},
            {"brake_pct", Floats(t.brake_pct)},
            {"tire_temp_c", Floats(t.tire_temp_c)},
            {"reference_speed_kmh", Floats(t.reference_speed_kmh)},
        };
    } else {
        out["telemetry"] = nullptr;
    }
    return out;
}

RunResult RunFromJson(const json& j) {
    RunResult run;
    run.run_id = j.value("run_id", 0);
    run.reference_run_id =
        j.contains("reference_run_id") && j["reference_run_id"].is_number()
            ? j["reference_run_id"].get<int>()
            : 0;
    run.display_name = Str(j, "display_name", "");
    run.user_saved = j.contains("is_user_saved") && j["is_user_saved"].is_boolean() &&
        j["is_user_saved"].get<bool>();
    run.track_setup_name = Str(j, "track_setup_name", "");
    run.vehicle_name = Str(j, "vehicle", "");
    run.track_name = Str(j, "track", "");
    run.engine_version = Str(j, "engine_version", "");
    run.sample_data = IsSampleEngine(run.engine_version) ||
        (j.contains("sample_data") && j["sample_data"].is_boolean() &&
         j["sample_data"].get<bool>());
    const json weather = j.value("weather", json::object());
    run.weather_preset = Str(weather, "preset", "Dry");
    run.air_c = Num(weather, "air_c", 0.0F);
    run.track_c = Num(weather, "track_c", 0.0F);
    run.lap_time_s = Num(j, "lap_time_s", 0.0F);
    run.lap_delta_s = Num(j, "lap_delta_s", 0.0F);
    run.top_speed_kmh = Num(j, "top_speed_kmh", 0.0F);
    run.top_speed_at_m = Num(j, "top_speed_at_m", 0.0F);
    run.top_speed_note = Str(j, "top_speed_note", "");
    const std::vector<float> sectors = FloatList(j, "sector_times_s");
    const std::vector<float> deltas = FloatList(j, "sector_deltas_s");
    for (int i = 0; i < 3; ++i) {
        run.sector_times_s[i] = i < static_cast<int>(sectors.size()) ? sectors[i] : 0.0F;
        run.sector_deltas_s[i] = i < static_cast<int>(deltas.size()) ? deltas[i] : 0.0F;
    }
    for (const json& s : j.value("sections", json::array())) {
        SectionResult section;
        section.seq = s.value("seq", 0);
        section.time_s = Num(s, "time_s", 0.0F);
        section.delta_s = Num(s, "delta_s", 0.0F);
        section.min_speed_kmh = Num(s, "min_speed_kmh", 0.0F);
        section.peak_brake_g = Num(s, "peak_brake_g", 0.0F);
        section.other_effects_s = Num(s, "other_effects_s", 0.0F);
        section.tradeoff = Str(s, "tradeoff", "");
        for (const json& e : s.value("effects", json::array())) {
            section.effects.push_back({
                Str(e, "setting", ""),
                Str(e, "value", ""),
                Str(e, "description", ""),
                Num(e, "seconds", 0.0F),
            });
        }
        run.sections.push_back(section);
    }
    const json tel = j.value("telemetry", json());
    if (tel.is_object()) {
        run.telemetry.spacing_m = Num(tel, "spacing_m", 5.0F);
        run.telemetry.speed_kmh = FloatList(tel, "speed_kmh");
        run.telemetry.throttle_pct = FloatList(tel, "throttle_pct");
        run.telemetry.brake_pct = FloatList(tel, "brake_pct");
        run.telemetry.tire_temp_c = FloatList(tel, "tire_temp_c");
        run.telemetry.reference_speed_kmh = FloatList(tel, "reference_speed_kmh");
    }
    return run;
}

RunSummary SummaryFromRunJson(const json& j) {
    const RunResult run = RunFromJson(j);
    RunSummary s;
    s.run_id = run.run_id;
    s.date = Str(j, "date", "");
    s.display_name = run.display_name;
    s.track_setup_name = run.track_setup_name;
    s.vehicle_name = run.vehicle_name;
    s.track_name = run.track_name;
    s.weather_preset = run.weather_preset;
    s.air_c = run.air_c;
    s.track_c = run.track_c;
    s.lap_time_s = run.lap_time_s;
    s.top_speed_kmh = run.top_speed_kmh;
    s.sample_data = run.sample_data;
    s.user_saved = run.user_saved;
    s.has_saved_car = j.contains("has_saved_car") && j["has_saved_car"].is_boolean() &&
        j["has_saved_car"].get<bool>();
    for (int i = 0; i < 3; ++i) {
        s.sector_times_s[i] = run.sector_times_s[i];
    }
    for (const SectionResult& section : run.sections) {
        s.section_times_s.push_back(section.time_s);
    }
    // Runs imported from a history file only know the car's name; don't
    // invent setup values for them.
    if (j.contains("car_snapshot") && j["car_snapshot"].is_object() &&
        j["car_snapshot"].contains("components")) {
        s.setup = apex::db::Database::SetupLabels(j["car_snapshot"]);
        s.car_snapshot = j["car_snapshot"].dump();
    } else {
        s.setup = {{"Car", s.vehicle_name}};
    }
    s.telemetry_spacing_m = run.telemetry.spacing_m;
    s.speed_kmh = run.telemetry.speed_kmh;
    return s;
}

// ---- Files -------------------------------------------------------------------

std::string ExpandHome(const std::string& path) {
    if (path.size() >= 1 && path[0] == '~' && (path.size() == 1 || path[1] == '/')) {
        const char* home = std::getenv("HOME");
#ifdef _WIN32
        if (!home) {
            home = std::getenv("USERPROFILE");
        }
#endif
        if (home) {
            return std::string(home) + path.substr(1);
        }
    }
    return path;
}

bool EnsureDir(const std::string& dir, std::string* error) {
    if (dir.empty()) {
        return true;
    }
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
    if (ec) {
        if (error) {
            *error = "Couldn't create " + dir + ": " + ec.message();
        }
        return false;
    }
    return true;
}

bool EnsureParentDir(const std::string& path, std::string* error) {
    const std::filesystem::path parent = std::filesystem::u8path(path).parent_path();
    return EnsureDir(parent.u8string(), error);
}

bool WriteTextFile(const std::string& path, const std::string& text, std::string* error) {
    if (!EnsureParentDir(path, error)) {
        return false;
    }
    std::ofstream out(std::filesystem::u8path(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        if (error) {
            *error = "Couldn't write " + path;
        }
        return false;
    }
    out << text;
    return static_cast<bool>(out);
}

bool ReadTextFile(const std::string& path, std::string* text, std::string* error) {
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) {
        if (error) {
            *error = "Couldn't open " + path;
        }
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    *text = buffer.str();
    return true;
}

}  // namespace storage
