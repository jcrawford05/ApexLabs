#include "sim_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "apex/physics/params.h"
#include "apex/physics/solver.h"
#include "apex/physics/units.h"

namespace ap = apex::physics;

const char* const kPhysicsEngineVersion = "apex_physics 0.1.0 (placeholder track conditions)";

namespace {

constexpr double kSolverStepM = 2.0;
constexpr float kTelemetrySpacingM = 5.0F;

// ---- Loading ------------------------------------------------------------------

// physics/data, loaded once per folder.
const ap::PhysicsData& DataFor(const std::string& dir) {
    static std::mutex mutex;
    static std::map<std::string, std::unique_ptr<ap::PhysicsData>> cache;
    std::lock_guard<std::mutex> lock(mutex);
    auto& slot = cache[dir];
    if (!slot) slot = std::make_unique<ap::PhysicsData>(ap::LoadPhysicsData(dir));
    return *slot;
}

const char* SegmentTypeKey(SegmentType type) {
    switch (type) {
        case SegmentType::Straight: return "straight";
        case SegmentType::Braking: return "braking";
        case SegmentType::Corner: return "corner";
    }
    return "straight";
}

ap::TrackModel ToTrackModel(const Track& track) {
    ap::TrackModel model;
    model.name = track.name;
    for (const Segment& s : track.segments) {
        ap::TrackSegment seg;
        seg.seq = s.seq;
        seg.name = s.name;
        seg.type = SegmentTypeKey(s.type);
        seg.sector = std::max(1, s.sector);
        seg.length_m = s.length_m;
        seg.radius_m = s.type == SegmentType::Corner ? s.radius_m : 0.0;
        model.segments.push_back(seg);
    }
    for (const TrackPoint& p : track.geometry) {
        model.geometry_m.emplace_back(p.x, p.y);
        model.elevation_m.push_back(p.z);
    }
    return model;
}

// Throws ap::ParamError with a readable reason if the track cannot be solved.
void CheckTrack(const Track& track, const ap::TrackModel& model) {
    if (model.segments.empty()) throw ap::ParamError(track.name + " has no segments");
    for (const ap::TrackSegment& s : model.segments) {
        if (s.length_m <= 0.0) throw ap::ParamError(track.name + ": segment " + s.name + " has no length");
        if (model.geometry_m.empty() && s.type == "corner" && s.radius_m <= 0.0) {
            throw ap::ParamError(track.name + ": corner " + s.name + " has no radius");
        }
    }
    if (!model.geometry_m.empty() && model.geometry_m.size() < 8) {
        throw ap::ParamError(track.name + ": the track outline has too few points");
    }
}

ap::SetupValues ToSetupValues(const Vehicle& v) {
    ap::SetupValues s;
    s.front_wing_angle_deg = v.front_wing_deg;
    s.rear_wing_angle_deg = v.rear_wing_deg;
    s.front_ride_height_mm = v.front_ride_height_mm;
    s.rear_ride_height_mm = v.rear_ride_height_mm;
    s.tire_pressure_front_psi = v.pressure_front_psi;
    s.tire_pressure_rear_psi = v.pressure_rear_psi;
    s.power_map = v.power_map;
    s.final_drive = v.final_drive;
    s.shift_rpm = v.shift_rpm;
    s.ballast_kg = v.ballast_kg;
    s.ballast_front_pct = v.ballast_front_pct;
    s.brake_bias_front_pct = v.brake_bias_front_pct;
    s.brake_cooling = v.brake_cooling;
    return s;
}

// The UI's Vehicle has no chassis or regulation choice yet: use the data's
// default chassis (the only one) and default era.
ap::CarParams ToCarParams(const ap::PhysicsData& data, const Vehicle& v) {
    const std::string chassis = data.chassis.empty() ? "" : data.chassis.begin()->first;
    return ap::MakeCar(data, v.name, ToSetupValues(v), v.engine_name, v.SelectedTire().name,
                       v.aero_name, chassis, v.brakes_name, data.default_era);
}

ap::Environment ToEnvironment(const ap::PhysicsData& data, const Weather& w, const SurfaceSettings& s) {
    ap::Environment env = ap::DefaultEnvironment(data);
    env.preset = WeatherPresetName(w.preset);
    env.air_temp_k = ap::units::CToK(w.air_c);
    env.track_temp_k = ap::units::CToK(w.track_c);
    env.relative_humidity = ap::units::PctToFrac(std::clamp(w.humidity_pct, 0.0F, 100.0F));
    env.wind_speed_m_s = ap::units::KmhToMs(std::max(0.0F, w.wind_kmh));
    env.rain_frac = ap::units::PctToFrac(std::clamp(w.rain_pct, 0.0F, 100.0F));
    env.grip_state = ap::kGripStates[std::clamp(s.grip_state, 0, 2)];
    env.roughness_frac = ap::units::PctToFrac(std::clamp(s.roughness_pct, 0.0F, 100.0F));
    env.track_evolution = s.track_evolution;
    return env;
}

ap::SolverConfig ToConfig(const SimulationSettings& sim) {
    ap::SolverConfig c = ap::DefaultSolverConfig();
    c.ds_m = kSolverStepM;
    c.telemetry_spacing_m = kTelemetrySpacingM;
    c.laps = std::max(1, sim.laps);
    c.standing_start = sim.start == 1;
    c.start_fuel_kg = std::max(0.0F, sim.fuel_kg);
    return c;
}

// ---- Setup effects ---------------------------------------------------------------

// Setting groups that can be put back to the default car to see how much each
// moved a section (the Results screen's "effects").
struct SettingGroup {
    const char* name;
    std::function<void(Vehicle&, const Vehicle&)> reset;  // (car, baseline)
    std::function<std::string(const Vehicle&)> value;
    const char* gained[3];  // straight, braking, corner
    const char* lost[3];
};

std::string Format(const char* fmt, double a, double b = 0.0) {
    char buffer[96];
    std::snprintf(buffer, sizeof(buffer), fmt, a, b);
    return buffer;
}

const std::vector<SettingGroup>& Groups() {
    static const std::vector<SettingGroup> groups = {
        {"Wing angles",
         [](Vehicle& v, const Vehicle& b) { v.front_wing_deg = b.front_wing_deg; v.rear_wing_deg = b.rear_wing_deg; },
         [](const Vehicle& v) { return Format("F %.1f\xC2\xB0 / R %.1f\xC2\xB0", v.front_wing_deg, v.rear_wing_deg); },
         {"Less drag lets the car reach a higher speed on the straight.",
          "More downforce adds grip, so the car can brake later.",
          "More downforce lets the car carry more speed through the corner."},
         {"Extra drag costs straight-line speed.",
          "Less downforce means less grip, so the car has to brake earlier.",
          "Less downforce means less grip through the corner."}},
        {"Ride height",
         [](Vehicle& v, const Vehicle& b) {
             v.front_ride_height_mm = b.front_ride_height_mm;
             v.rear_ride_height_mm = b.rear_ride_height_mm;
         },
         [](const Vehicle& v) { return Format("F %.0f mm / R %.0f mm", v.front_ride_height_mm, v.rear_ride_height_mm); },
         {"The floor and rake trade less drag for this straight.",
          "The floor makes more downforce here, so braking is stronger.",
          "The floor makes more downforce through this corner."},
         {"The floor and rake add drag on this straight.",
          "The floor makes less downforce (or stalls) under braking.",
          "The floor makes less downforce (or stalls) through this corner."}},
        {"Tire pressures",
         [](Vehicle& v, const Vehicle& b) {
             v.pressure_front_psi = b.pressure_front_psi;
             v.pressure_rear_psi = b.pressure_rear_psi;
         },
         [](const Vehicle& v) { return Format("F %.1f / R %.1f psi", v.pressure_front_psi, v.pressure_rear_psi); },
         {"Pressures closer to the optimum give more traction.",
          "Pressures closer to the optimum give more braking grip.",
          "Pressures closer to the optimum give more cornering grip."},
         {"Pressures away from the optimum cost traction.",
          "Pressures away from the optimum cost braking grip.",
          "Pressures away from the optimum cost cornering grip."}},
        {"Tires",
         [](Vehicle& v, const Vehicle& b) { v.compound = b.compound; },
         [](const Vehicle& v) { return std::string(v.SelectedTire().name); },
         {"This compound gives more traction here.", "This compound gives more braking grip here.",
          "This compound gives more grip in this corner."},
         {"This compound gives up traction here.", "This compound gives up braking grip here.",
          "This compound gives up grip in this corner."}},
        {"Power map",
         [](Vehicle& v, const Vehicle& b) { v.power_map = b.power_map; },
         [](const Vehicle& v) { return v.power_map; },
         {"More power pulls the car harder down the straight.", "More power reaches a higher speed before braking.",
          "More power pulls the car harder out of the corner."},
         {"Less power costs acceleration and top speed.", "Less power means a lower speed into the braking zone.",
          "Less power costs acceleration out of the corner."}},
        {"Gearing",
         [](Vehicle& v, const Vehicle& b) { v.final_drive = b.final_drive; v.shift_rpm = b.shift_rpm; },
         [](const Vehicle& v) { return Format("final drive %.2f, shift %.0f rpm", v.final_drive, v.shift_rpm); },
         {"The gearing keeps the engine nearer peak power here.", "The gearing reaches a higher speed before braking.",
          "The gearing suits the corner exit better."},
         {"The gearing keeps the engine further from peak power (or hits the rev limit).",
          "The gearing tops out earlier before braking.", "The gearing suits the corner exit less well."}},
        {"Ballast",
         [](Vehicle& v, const Vehicle& b) { v.ballast_kg = b.ballast_kg; v.ballast_front_pct = b.ballast_front_pct; },
         [](const Vehicle& v) { return Format("%.0f kg, %.0f%% front", v.ballast_kg, v.ballast_front_pct); },
         {"A lighter car accelerates a little better.", "The weight balance suits braking better.",
          "The weight balance suits this corner better."},
         {"Extra mass costs acceleration.", "Extra mass or the balance costs braking.",
          "Extra mass or the balance costs cornering speed."}},
        {"Brake bias",
         [](Vehicle& v, const Vehicle& b) { v.brake_bias_front_pct = b.brake_bias_front_pct; },
         [](const Vehicle& v) { return Format("%.1f%% front", v.brake_bias_front_pct); },
         {"", "A bias closer to the load split lets both axles brake fully.",
          "A better bias helps braking into the corner."},
         {"", "A bias away from the load split locks one axle first.",
          "The bias costs braking into the corner."}},
        {"Brake cooling",
         [](Vehicle& v, const Vehicle& b) { v.brake_cooling = b.brake_cooling; },
         [](const Vehicle& v) { return v.brake_cooling; },
         {"Smaller ducts cut drag.", "More cooling keeps the brakes at full strength.",
          "More cooling keeps the brakes at full strength."},
         {"Open ducts add drag.", "Closed ducts let the brakes fade.", "Closed ducts let the brakes fade."}},
    };
    return groups;
}

int TypeIndex(SegmentType t) {
    return t == SegmentType::Straight ? 0 : t == SegmentType::Braking ? 1 : 2;
}

// Solve and return the lap shown on Results: the fastest lap of the run.
struct Solved {
    ap::RunSolution run;
    const ap::LapSolution& Lap() const { return run.FastestLap(); }
};

Solved Solve(const ap::PhysicsData& data, const ap::TrackModel& model, const Vehicle& vehicle,
             const ap::Environment& env, const ap::SolverConfig& config) {
    const ap::CarParams car = ToCarParams(data, vehicle);
    return Solved{ap::SolveRun(car, model, env, data.calibration, config)};
}

float Round3(double x) { return static_cast<float>(std::round(x * 1000.0) / 1000.0); }

}  // namespace

bool MakePhysicsRun(
    const Track& track,
    const Vehicle& vehicle,
    const Weather& weather,
    const SurfaceSettings& surface,
    const SimulationSettings& simulation,
    const std::string& physics_data_dir,
    RunResult* out,
    std::string* why_not) {
    try {
        const ap::PhysicsData& data = DataFor(physics_data_dir);
        const ap::TrackModel model = ToTrackModel(track);
        CheckTrack(track, model);
        const ap::Environment env = ToEnvironment(data, weather, surface);
        const ap::SolverConfig config = ToConfig(simulation);

        const Solved main = Solve(data, model, vehicle, env, config);
        const ap::LapSolution& lap = main.Lap();
        const int shown_lap = main.run.FastestLapIndex();

        // The same lap for the default car and for this car with each setting
        // group put back to the default.
        const Vehicle baseline;
        const Solved base = Solve(data, model, baseline, env, config);
        std::vector<std::vector<double>> without;  // [group][segment] seconds
        for (const SettingGroup& g : Groups()) {
            Vehicle v = vehicle;
            g.reset(v, baseline);
            const Solved s = Solve(data, model, v, env, config);
            without.push_back(s.run.laps[shown_lap].segment_times_s);
        }

        RunResult run;
        run.sample_data = false;
        run.engine_version = kPhysicsEngineVersion;
        run.vehicle_name = vehicle.name;
        run.track_name = track.name;
        run.weather_preset = WeatherPresetName(weather.preset);
        run.air_c = weather.air_c;
        run.track_c = weather.track_c;
        run.top_speed_kmh = static_cast<float>(ap::units::MsToKmh(lap.top_speed_m_s));
        run.top_speed_at_m = static_cast<float>(lap.top_speed_at_m);

        // Telemetry every 5 m.
        const ap::Telemetry tel = ap::Resample(lap, kTelemetrySpacingM);
        run.telemetry.spacing_m = kTelemetrySpacingM;
        for (size_t k = 0; k < tel.distance_m.size(); ++k) {
            run.telemetry.speed_kmh.push_back(static_cast<float>(ap::units::MsToKmh(tel.speed_m_s[k])));
            run.telemetry.throttle_pct.push_back(static_cast<float>(ap::units::FracToPct(tel.throttle[k])));
            run.telemetry.brake_pct.push_back(static_cast<float>(ap::units::FracToPct(tel.brake[k])));
            run.telemetry.tire_temp_c.push_back(static_cast<float>(ap::units::KToC(tel.tire_temp_k[k])));
        }
        run.telemetry.reference_speed_kmh = run.telemetry.speed_kmh;

        double lap_total = 0.0;
        double segment_start = 0.0;
        const ap::LapSolution& base_lap = base.run.laps[shown_lap];
        for (size_t i = 0; i < track.segments.size(); ++i) {
            const Segment& seg = track.segments[i];
            SectionResult r;
            r.seq = seg.seq;
            const double t = lap.segment_times_s[i];
            r.time_s = Round3(t);
            r.min_speed_kmh = static_cast<float>(std::round(ap::units::MsToKmh(lap.segment_min_speed_m_s[i])));
            r.peak_brake_g = static_cast<float>(std::round(lap.segment_peak_brake_m_s2[i] / ap::units::kG * 10.0) / 10.0);

            struct Moved {
                size_t group;
                double seconds;
            };
            std::vector<Moved> moved;
            for (size_t g = 0; g < Groups().size(); ++g) {
                const double seconds = t - without[g][i];
                if (std::fabs(seconds) >= 0.005) moved.push_back({g, seconds});
            }
            std::sort(moved.begin(), moved.end(), [](const Moved& x, const Moved& y) {
                return std::fabs(x.seconds) > std::fabs(y.seconds);
            });
            if (moved.size() > 3) moved.resize(3);
            double shown = 0.0;
            for (const Moved& m : moved) {
                const SettingGroup& g = Groups()[m.group];
                Effect e;
                e.setting = g.name;
                e.value = g.value(vehicle);
                const int type = TypeIndex(seg.type);
                e.description = m.seconds < 0.0 ? g.gained[type] : g.lost[type];
                e.seconds = Round3(m.seconds);
                shown += e.seconds;
                r.effects.push_back(e);
            }
            // Everything else that differs from the default car, conditions
            // excepted (both laps share them), including interactions.
            r.other_effects_s = Round3((t - base_lap.segment_times_s[i]) - shown);
            run.sections.push_back(r);

            lap_total += r.time_s;
            const int sector = std::clamp(seg.sector, 1, 3);
            run.sector_times_s[sector - 1] += r.time_s;
            const double segment_end = segment_start + seg.length_m;
            if (lap.top_speed_at_m >= segment_start && lap.top_speed_at_m < segment_end) {
                run.top_speed_note = "On " + seg.name;
            }
            segment_start = segment_end;
        }
        // The rounded sections add up to the lap time shown.
        run.lap_time_s = static_cast<float>(lap_total);
        if (simulation.laps > 1) {
            char note[64];
            std::snprintf(note, sizeof(note), "Fastest of %d laps (lap %d)", static_cast<int>(main.run.laps.size()),
                          shown_lap + 1);
            run.top_speed_note = run.top_speed_note.empty() ? note : run.top_speed_note + " \xC2\xB7 " + note;
        }
        *out = run;
        return true;
    } catch (const std::exception& e) {
        if (why_not) *why_not = std::string("The physics engine could not run this lap: ") + e.what();
        return false;
    }
}

float PhysicsLapTime(
    const Track& track,
    const Vehicle& vehicle,
    const Weather& weather,
    const SurfaceSettings& surface,
    const SimulationSettings& simulation,
    const std::string& physics_data_dir) {
    try {
        const ap::PhysicsData& data = DataFor(physics_data_dir);
        const ap::TrackModel model = ToTrackModel(track);
        CheckTrack(track, model);
        const Solved s = Solve(data, model, vehicle, ToEnvironment(data, weather, surface), ToConfig(simulation));
        return static_cast<float>(s.Lap().lap_time_s);
    } catch (const std::exception&) {
        return -1.0F;
    }
}
