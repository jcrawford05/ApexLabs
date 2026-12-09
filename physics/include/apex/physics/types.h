// Solver input and output types (port of apexphys/types.py). All values SI.
//
// These are the physics-side structures, separate from the desktop UI structs
// (Vehicle, Track, Weather, ...); desktop/src/sim_bridge maps one to the other.
#pragma once

#include <array>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace apex::physics {

// ---------------------------------------------------------------- components

struct PowerUnit {
    std::string name;
    double mass_kg = 0.0;
    double max_omega_rad_s = 0.0;
    std::map<std::string, double> map_scales;  // power map name -> torque scale
    std::vector<std::pair<double, double>> torque_curve;  // (omega rad/s, N.m), rising
    std::vector<double> gear_ratios;  // first gear first
    double driveline_efficiency = 1.0;
    double engine_inertia_kg_m2 = 0.0;
    double wheel_inertia_total_kg_m2 = 0.0;
};

struct TireCompound {
    std::string name;
    std::string short_name;
    double mass_kg = 0.0;
    double peak_grip_coeff = 0.0;  // mu_ref of C4
    double optimal_temp_k = 0.0;
    double wear_rate_per_m = 0.0;
    double load_sensitivity = 0.0;
    double reference_load_n = 1.0;
    double optimal_pressure_pa = 0.0;  // cold, absolute
    double pressure_loss_per_pa2 = 0.0;
    // Placeholder track-condition response (conditions.h).
    std::array<double, 3> wet_grip_factors{1.0, 1.0, 1.0};  // dry, damp, wet
    double optimal_track_temp_k = 311.15;
    double grip_loss_per_lap = 0.0;
};

struct Wing {
    double area_m2 = 0.0;
    double aspect_ratio = 1.0;
    double efficiency = 1.0;
    double cd0 = 0.0;
    double zero_lift_angle_rad = 0.0;
    double stall_angle_rad = 0.0;
    double lift_slope_per_rad = 0.0;
    double ground_effect_gain = 0.0;
    double ref_height_m = 0.0;  // 0 = no ground effect
};

struct Floor {
    double area_m2 = 0.0;
    double cl_ref = 0.0;
    double cd0 = 0.0;
    double drag_k = 0.0;
    double aero_balance_front = 0.5;
    double ref_height_m = 0.0;
    double peak_height_m = 0.0;
    double stall_height_m = 0.0;
    double collapse_width_m = 1.0;
    double ground_effect_gain = 0.0;
    double ref_rake_rad = 0.0;
    double rake_gain_per_rad = 0.0;
};

struct AeroPackage {
    std::string name;
    double mass_kg = 0.0;
    Wing front_wing;
    Wing rear_wing;
    Floor floor;
    double body_drag_area_m2 = 0.0;
};

// Longitudinal positions as a fraction of the wheelbase behind the front axle.
struct PositionFrac {
    double base = 0.0;
    double driver = 0.0;
    double engine = 0.0;
    double tires = 0.0;
    double brakes = 0.0;
    double aero = 0.0;
    double fuel = 0.0;
    double mandatory_ballast = 0.0;
};

struct Chassis {
    std::string name;
    double mass_kg = 0.0;
    double driver_mass_kg = 0.0;
    double wheelbase_m = 1.0;
    double cg_height_m = 0.0;
    double tire_radius_m = 0.33;
    double front_ride_stiffness_n_per_m = 1.0;
    double rear_ride_stiffness_n_per_m = 1.0;
    PositionFrac position_frac;
};

struct BrakeSet {
    std::string name;
    double mass_kg = 0.0;
};

struct RegulationRule {
    std::string key;
    bool is_number = false;
    double number = 0.0;  // when is_number
    std::string text;  // the value as text otherwise
    std::string unit;
    std::string severity;
    std::string source_article;
};

struct RegulationEra {
    std::string name;
    bool is_sandbox = false;
    std::string source;
    std::map<std::string, RegulationRule> rules;

    // The rule's number, or nullopt when the era does not have it.
    std::optional<double> Number(const std::string& key) const;
};

inline constexpr std::array<const char*, 3> kGripStates{"Green", "Rubbered-in", "Dusty"};
inline constexpr std::array<const char*, 3> kBrakeCooling{"Closed", "Standard", "Open"};

// Placeholder [CAL] numbers for the track-condition effects. The defaults
// change nothing, so the effects only appear when calibration.json has them.
struct ConditionsCalibration {
    double damp_rain_frac = 0.30;
    double wet_rain_frac = 0.75;
    double standing_water_factor = 1.0;
    double track_temp_loss_per_k2 = 0.0;
    double track_temp_min_factor = 1.0;
    std::array<double, 3> grip_state_factors{1.0, 1.0, 1.0};  // per kGripStates
    double roughness_grip_loss = 0.0;
    double roughness_floor_loss = 0.0;
    double evolution_gain_per_lap = 0.0;
    double evolution_max_gain = 0.0;
    std::array<double, 3> brake_cooling_drag_factors{1.0, 1.0, 1.0};  // per kBrakeCooling
    std::array<double, 3> brake_cooling_brake_factors{1.0, 1.0, 1.0};
    double fuel_burn_kg_per_m = 0.0;
    double wind_from_rad = 0.0;  // 0 = from the north, pi/2 = from the east
    double tire_temp_k_per_g = 0.0;
    double tire_temp_reference_g = 0.0;
    double tire_temp_track_coupling = 0.0;
    double tire_temp_rain_cooling_k = 0.0;
};

struct Calibration {
    double sea_level_pressure_pa = 101325.0;
    double c_rr0 = 0.0;
    double c_rr2_s2_per_m2 = 0.0;
    ConditionsCalibration conditions;
};

// ----------------------------------------------------------------------- car

// The settings a user changes on the Car Setup screen.
struct CarSetup {
    double front_wing_rad = 0.0;
    double rear_wing_rad = 0.0;
    double front_ride_height_m = 0.0;
    double rear_ride_height_m = 0.0;
    double pressure_front_pa = 0.0;  // cold, gauge
    double pressure_rear_pa = 0.0;  // cold, gauge
    std::string power_map = "Race";
    double final_drive = 1.0;
    double shift_omega_rad_s = 0.0;
    double ballast_kg = 0.0;
    double ballast_front_frac = 0.5;
    double brake_bias_front = 0.5;
    std::string brake_cooling = "Standard";
};

struct CarParams {
    std::string name;
    CarSetup setup;
    PowerUnit power_unit;
    TireCompound tire;
    AeroPackage aero;
    Chassis chassis;
    BrakeSet brakes;
    RegulationEra era;
};

// --------------------------------------------------------------------- track

struct TrackSegment {
    int seq = 0;
    std::string name;
    std::string type;  // "straight", "braking" or "corner"
    int sector = 1;
    double length_m = 0.0;
    double radius_m = 0.0;  // 0 unless a corner

    double CurvaturePerM() const { return type == "corner" ? 1.0 / radius_m : 0.0; }
};

struct TrackModel {
    std::string name;
    std::vector<TrackSegment> segments;
    // Optional (x, y) outline in metres, evenly spaced from the start line;
    // when present the curvature (and heading) come from it.
    std::vector<std::pair<double, double>> geometry_m;
    std::vector<double> elevation_m;  // empty, or one height per outline point

    double LengthM() const;  // Python sum() of the segment lengths
    int CornerCount() const;
    int SectorCount() const;
};

// ------------------------------------------------------- environment and run

struct Environment {
    std::string preset = "Dry";
    double air_temp_k = 297.15;
    double track_temp_k = 311.15;
    double relative_humidity = 0.42;  // 0..1
    double wind_speed_m_s = 0.0;
    double rain_frac = 0.0;  // 0..1
    std::string grip_state = "Rubbered-in";
    double roughness_frac = 0.0;  // 0..1
    bool track_evolution = true;
    double sea_level_pressure_pa = 101325.0;
};

struct SolverConfig {
    double ds_m = 2.0;
    double telemetry_spacing_m = 5.0;
    int laps = 1;
    bool standing_start = false;
    double start_fuel_kg = 30.0;
};

// One solved lap on n equal steps. Node channels have n + 1 values, step
// channels n (step i runs from node i to node i + 1).
struct LapSolution {
    double ds_m = 0.0;
    bool standing_start = false;

    // Node channels
    std::vector<double> distance_m;
    std::vector<double> speed_m_s;
    std::vector<double> time_s;

    // Step channels
    std::vector<double> a_x_m_s2;
    std::vector<double> a_y_m_s2;
    std::vector<int> gear;
    std::vector<double> engine_omega_rad_s;
    std::vector<double> throttle;  // 0..1
    std::vector<double> brake;  // 0..1
    std::vector<double> tire_temp_k;  // placeholder (conditions.h)
    std::vector<double> drive_force_n;
    std::vector<double> brake_force_n;
    std::vector<double> resistance_force_n;
    std::vector<double> downforce_n;
    std::vector<int> segment;
    std::vector<int> sector;

    // Totals
    double lap_time_s = 0.0;
    std::vector<double> sector_times_s;
    std::vector<double> segment_times_s;
    std::vector<double> segment_min_speed_m_s;
    std::vector<double> segment_peak_brake_m_s2;
    double top_speed_m_s = 0.0;
    double top_speed_at_m = 0.0;
    double fuel_kg = 0.0;
    double grip_factor = 1.0;
};

// A run of one or more laps solved one after another.
struct RunSolution {
    std::vector<LapSolution> laps;

    double TotalTimeS() const;
    int FastestLapIndex() const;
    const LapSolution& FastestLap() const { return laps[FastestLapIndex()]; }
};

}  // namespace apex::physics
