// Golden parity: the C++ port must reproduce the Python reference's outputs
// stored in physics/golden (written by physics/py/tools/make_golden.py).
//
// Tolerances (integration plan section 5.1): per-function values to a
// relative 1e-9, lap channels to a relative 1e-6 and lap times to 1e-4 s.
// A larger gap means the port diverged; investigate, don't loosen.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <cmath>
#include <filesystem>
#include <set>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

#include <nlohmann/json.hpp>

#include "apex/physics/conditions.h"
#include "apex/physics/params.h"
#include "apex/physics/powertrain.h"
#include "apex/physics/solver.h"
#include "apex/physics/straight_line.h"
#include "apex/physics/tire.h"

using nlohmann::json;
namespace ap = apex::physics;

namespace {

const std::string kRoot = APEX_REPO_ROOT;
constexpr double kFunctionRel = 1e-9;
constexpr double kFunctionAbs = 1e-12;
constexpr double kChannelRel = 1e-6;
constexpr double kChannelAbs = 1e-9;
constexpr double kLapTimeAbs = 1e-4;

json ReadGolden(const std::string& name) {
    std::ifstream in(kRoot + "/physics/golden/" + name, std::ios::binary);
    REQUIRE_MESSAGE(in.good(), "missing golden file " << name);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return json::parse(buffer.str());
}

const ap::PhysicsData& Data() {
    static const ap::PhysicsData data = ap::LoadPhysicsData(kRoot + "/physics/data");
    return data;
}

// Counts mismatches and reports the first few of each check with their place.
class Checker {
public:
    explicit Checker(std::string file) : file_(std::move(file)) {}

    void Number(double actual, const json& expected, double rel, double abs, const std::string& where) {
        ++checks_;
        if (expected.is_null()) {
            Fail(std::isinf(actual), where, actual, "null (infinite)");
            return;
        }
        const double e = expected.get<double>();
        const double tol = std::max(abs, rel * std::fabs(e));
        std::ostringstream s;
        s.precision(17);
        s << e;
        Fail(std::fabs(actual - e) <= tol, where, actual, s.str());
    }

    void Exact(const std::string& actual, const std::string& expected, const std::string& where) {
        ++checks_;
        if (actual != expected) Report(where, actual, expected);
    }

    void Int(long long actual, long long expected, const std::string& where) {
        ++checks_;
        if (actual != expected) Report(where, std::to_string(actual), std::to_string(expected));
    }

    template <typename T>
    void Channel(const std::vector<T>& actual, const json& expected, double rel, double abs,
                 const std::string& where) {
        if (actual.size() != expected.size()) {
            Report(where + " size", std::to_string(actual.size()), std::to_string(expected.size()));
            return;
        }
        for (size_t i = 0; i < actual.size(); ++i) {
            if constexpr (std::is_integral_v<T>) {
                Int(actual[i], expected[i].get<long long>(), where + "[" + std::to_string(i) + "]");
            } else {
                Number(actual[i], expected[i], rel, abs, where + "[" + std::to_string(i) + "]");
            }
        }
    }

    void Finish() const {
        MESSAGE(file_ << ": " << checks_ << " checks, " << failures_ << " mismatches");
        CHECK_MESSAGE(failures_ == 0, file_ << ": " << failures_ << " mismatches");
    }

private:
    void Fail(bool ok, const std::string& where, double actual, const std::string& expected) {
        if (ok) return;
        std::ostringstream s;
        s.precision(17);
        s << actual;
        Report(where, s.str(), expected);
    }

    void Report(const std::string& where, const std::string& actual, const std::string& expected) {
        if (++failures_ <= 15) {
            MESSAGE(file_ << " " << where << ": got " << actual << ", expected " << expected);
        }
    }

    std::string file_;
    long long checks_ = 0;
    long long failures_ = 0;
};

ap::Environment EnvironmentFrom(const json& header) {
    const json& e = header.at("environment");
    ap::Environment env = ap::DefaultEnvironment(Data());
    env.air_temp_k = e.at("air_temp_k").get<double>();
    env.relative_humidity = e.at("relative_humidity").get<double>();
    env.sea_level_pressure_pa = e.at("sea_level_pressure_pa").get<double>();
    env.track_temp_k = e.at("track_temp_k").get<double>();
    env.wind_speed_m_s = e.at("wind_speed_m_s").get<double>();
    env.rain_frac = e.at("rain_frac").get<double>();
    env.grip_state = e.at("grip_state").get<std::string>();
    env.roughness_frac = e.at("roughness_frac").get<double>();
    env.track_evolution = e.at("track_evolution").get<bool>();
    return env;
}

ap::CarParams CarFrom(const json& header) {
    ap::CarParams car = ap::LoadCar(kRoot + "/" + header.at("car").get<std::string>(), Data());
    if (header.contains("car_changes")) {
        const json& changes = header.at("car_changes");
        if (changes.contains("tire")) {
            car.tire = Data().tire_compounds.at(changes.at("tire").get<std::string>());
        }
        if (changes.contains("brake_cooling")) {
            car.setup.brake_cooling = changes.at("brake_cooling").get<std::string>();
        }
    }
    return car;
}

void CheckLap(Checker& c, const ap::LapSolution& lap, const json& g, const std::string& where) {
    c.Number(lap.lap_time_s, g.at("lap_time_s"), 0.0, kLapTimeAbs, where + "lap_time_s");
    c.Number(lap.fuel_kg, g.at("fuel_kg"), kFunctionRel, kFunctionAbs, where + "fuel_kg");
    c.Number(lap.grip_factor, g.at("grip_factor"), kFunctionRel, kFunctionAbs, where + "grip_factor");
    c.Channel(lap.sector_times_s, g.at("sector_times_s"), kChannelRel, kChannelAbs, where + "sector_times_s");
    c.Channel(lap.segment_times_s, g.at("segment_times_s"), kChannelRel, kChannelAbs, where + "segment_times_s");
    c.Channel(lap.segment_min_speed_m_s, g.at("segment_min_speed_m_s"), kChannelRel, kChannelAbs,
              where + "segment_min_speed_m_s");
    c.Channel(lap.segment_peak_brake_m_s2, g.at("segment_peak_brake_m_s2"), kChannelRel, kChannelAbs,
              where + "segment_peak_brake_m_s2");
    c.Number(lap.top_speed_m_s, g.at("top_speed_m_s"), kChannelRel, kChannelAbs, where + "top_speed_m_s");
    c.Number(lap.top_speed_at_m, g.at("top_speed_at_m"), kChannelRel, kChannelAbs, where + "top_speed_at_m");
    c.Channel(lap.speed_m_s, g.at("speed_m_s"), kChannelRel, kChannelAbs, where + "speed_m_s");
    c.Channel(lap.gear, g.at("gear"), 0.0, 0.0, where + "gear");
    c.Channel(lap.throttle, g.at("throttle"), kChannelRel, kChannelAbs, where + "throttle");
    c.Channel(lap.brake, g.at("brake"), kChannelRel, kChannelAbs, where + "brake");
    c.Channel(lap.tire_temp_k, g.at("tire_temp_k"), kChannelRel, kChannelAbs, where + "tire_temp_k");
}

ap::SolverConfig ConfigFrom(const json& g) {
    ap::SolverConfig config = ap::DefaultSolverConfig();
    config.ds_m = g.at("ds_m").get<double>();
    config.standing_start = g.at("standing_start").get<bool>();
    config.start_fuel_kg = g.at("fuel_kg").get<double>();
    if (g.contains("laps")) config.laps = g.at("laps").get<int>();
    return config;
}

}  // namespace

TEST_CASE("functions.json: Core module functions") {
    const json g = ReadGolden("functions.json");
    const ap::CarParams car = CarFrom(g);
    const ap::Environment env = EnvironmentFrom(g);
    const ap::Calibration& cal = Data().calibration;
    const ap::StraightLineCase sc = ap::MakeCase(car, env, cal, g.at("fuel_kg").get<double>());
    Checker c("functions.json");
    int i = 0;
    for (const json& item : g.at("cases")) {
        const std::string fn = item.at("function").get<std::string>();
        const json& a = item.at("args");
        const json& x = item.at("expected");
        const std::string w = "cases[" + std::to_string(i++) + "] " + fn;
        auto num = [&](const char* key) { return a.at(key).get<double>(); };
        auto check = [&](double actual) { c.Number(actual, x, kFunctionRel, kFunctionAbs, w); };
        if (fn == "air_density") {
            check(ap::atmosphere::AirDensity(num("pressure_pa"), num("temp_k"), num("relative_humidity")));
        } else if (fn == "mass_properties") {
            const ap::MassProperties m = ap::ComputeMassProperties(car, num("fuel_kg"));
            c.Number(m.dry_parts_kg, x.at("dry_parts_kg"), kFunctionRel, kFunctionAbs, w + ".dry_parts_kg");
            c.Number(m.min_mass_kg, x.at("min_mass_kg"), kFunctionRel, kFunctionAbs, w + ".min_mass_kg");
            c.Number(m.mandatory_ballast_kg, x.at("mandatory_ballast_kg"), kFunctionRel, kFunctionAbs,
                     w + ".mandatory_ballast_kg");
            c.Number(m.overweight_kg, x.at("overweight_kg"), kFunctionRel, kFunctionAbs, w + ".overweight_kg");
            c.Number(m.total_kg, x.at("total_kg"), kFunctionRel, kFunctionAbs, w + ".total_kg");
            c.Number(m.x_cg_m, x.at("x_cg_m"), kFunctionRel, kFunctionAbs, w + ".x_cg_m");
            c.Number(m.FrontFraction(), x.at("front_fraction"), kFunctionRel, kFunctionAbs, w + ".front_fraction");
        } else if (fn == "engine_torque") {
            check(ap::powertrain::EngineTorque(car.power_unit, num("omega_rad_s")));
        } else if (fn == "peak_power") {
            check(ap::powertrain::PeakPower(car));
        } else if (fn == "gear_speed_limit") {
            check(ap::powertrain::GearSpeedLimit(car, a.at("gear").get<int>()));
        } else if (fn == "effective_mass") {
            check(ap::powertrain::EffectiveMass(car, num("mass_kg"), a.at("gear").get<int>()));
        } else if (fn == "gear_force") {
            check(ap::powertrain::GearForce(car, num("v_m_s"), a.at("gear").get<int>()));
        } else if (fn == "friction_coefficient") {
            check(ap::tire::FrictionCoefficient(car.tire, num("pressure_abs_pa"), num("load_n")));
        } else if (fn == "axle_loads") {
            double front = 0.0, rear = 0.0;
            ap::loads::AxleLoads(sc, num("v_m_s"), num("a_x_m_s2"), &front, &rear);
            c.Number(front, x.at("front_n"), kFunctionRel, kFunctionAbs, w + ".front_n");
            c.Number(rear, x.at("rear_n"), kFunctionRel, kFunctionAbs, w + ".rear_n");
        } else if (fn == "grip_capacity") {
            check(ap::loads::GripCapacity(sc, num("v_m_s"), num("a_x_m_s2")));
        } else if (fn == "select_gear") {
            c.Int(ap::powertrain::SelectGear(car, num("v_m_s")), x.get<long long>(), w);
        } else if (fn == "drive_force") {
            check(ap::powertrain::DriveForce(car, num("v_m_s")));
        } else if (fn == "force_envelope") {
            check(ap::powertrain::ForceEnvelope(car, num("v_m_s")));
        } else if (fn == "traction_limit") {
            check(ap::TractionLimit(sc, num("v_m_s")));
        } else if (fn == "resistance_force") {
            check(ap::ResistanceForce(sc, num("v_m_s")));
        } else if (fn == "normal_load") {
            check(ap::NormalLoad(sc, num("v_m_s")));
        } else if (fn == "corner_speed_limit") {
            check(ap::CornerSpeedLimit(sc, num("curvature_per_m")));
        } else if (fn == "lateral_use") {
            check(ap::LateralUse(sc, num("v_m_s"), num("curvature_per_m")));
        } else if (fn == "brake_state") {
            const ap::braking::BrakeState b = ap::SolverBrakeState(sc, num("v_m_s"), num("curvature_per_m"));
            c.Number(b.force_n, x.at("force_n"), kFunctionRel, kFunctionAbs, w + ".force_n");
            c.Number(b.front_load_n, x.at("front_load_n"), kFunctionRel, kFunctionAbs, w + ".front_load_n");
            c.Number(b.rear_load_n, x.at("rear_load_n"), kFunctionRel, kFunctionAbs, w + ".rear_load_n");
            c.Exact(b.limiting_axle, x.at("limiting_axle").get<std::string>(), w + ".limiting_axle");
            c.Number(b.IdealBiasFront(), x.at("ideal_bias_front"), kFunctionRel, kFunctionAbs,
                     w + ".ideal_bias_front");
        } else if (fn == "max_acceleration") {
            check(ap::MaxAcceleration(sc, num("v_m_s"), num("curvature_per_m")));
        } else if (fn == "max_deceleration") {
            check(ap::MaxDeceleration(sc, num("v_m_s"), num("curvature_per_m")));
        } else if (fn == "top_speed") {
            std::string limit;
            const double v = ap::TopSpeed(sc, &limit);
            c.Number(v, x.at("v_m_s"), kFunctionRel, kFunctionAbs, w + ".v_m_s");
            c.Exact(limit, x.at("limit").get<std::string>(), w + ".limit");
        } else {
            FAIL("functions.json has a function the C++ test does not know: " << fn);
        }
    }
    c.Finish();
}

TEST_CASE("conditions.json: track-condition functions") {
    const json g = ReadGolden("conditions.json");
    const ap::CarParams car = CarFrom(g);
    const ap::Environment env = EnvironmentFrom(g);
    const ap::ConditionsCalibration& cc = Data().calibration.conditions;
    Checker c("conditions.json");
    int i = 0;
    for (const json& item : g.at("cases")) {
        const std::string fn = item.at("function").get<std::string>();
        const json& a = item.at("args");
        const json& x = item.at("expected");
        const std::string w = "cases[" + std::to_string(i++) + "] " + fn;
        auto num = [&](const char* key) { return a.at(key).get<double>(); };
        auto check = [&](double actual) { c.Number(actual, x, kFunctionRel, kFunctionAbs, w); };
        ap::Environment e = env;
        if (fn == "wet_grip_factor") {
            check(ap::conditions::WetGripFactor(Data().tire_compounds.at(a.at("compound")), cc, num("rain_frac")));
        } else if (fn == "track_temp_factor") {
            e.track_temp_k = num("track_temp_k");
            e.rain_frac = num("rain_frac");
            check(ap::conditions::TrackTempFactor(Data().tire_compounds.at(a.at("compound")), cc, e));
        } else if (fn == "surface_factor") {
            e.grip_state = a.at("grip_state").get<std::string>();
            e.roughness_frac = num("roughness_frac");
            check(ap::conditions::SurfaceFactor(cc, e));
        } else if (fn == "floor_factor") {
            e.roughness_frac = num("roughness_frac");
            check(ap::conditions::FloorFactor(cc, e));
        } else if (fn == "grip_factor") {
            e.track_evolution = a.at("track_evolution").get<bool>();
            check(ap::conditions::GripFactor(car, e, cc, a.at("lap_index").get<int>()));
        } else if (fn == "drag_factor" || fn == "brake_force_factor") {
            ap::CarParams cooled = car;
            cooled.setup.brake_cooling = a.at("brake_cooling").get<std::string>();
            check(fn == "drag_factor" ? ap::conditions::DragFactor(cooled, cc)
                                      : ap::conditions::BrakeForceFactor(cooled, cc));
        } else if (fn == "headwind_m_s") {
            e.wind_speed_m_s = num("wind_speed_m_s");
            check(ap::conditions::HeadwindMs(e, cc, num("heading_rad")));
        } else if (fn == "fuel_after_laps") {
            check(ap::conditions::FuelAfterLaps(num("start_fuel_kg"), cc, num("lap_length_m"),
                                                a.at("laps").get<int>()));
        } else if (fn == "tire_temperature_k") {
            e.rain_frac = num("rain_frac");
            check(ap::conditions::TireTemperatureK(car.tire, e, cc, num("a_x_m_s2"), num("a_y_m_s2")));
        } else {
            FAIL("conditions.json has a function the C++ test does not know: " << fn);
        }
    }
    c.Finish();
}

TEST_CASE("lap files") {
    for (const char* name : {"demo_circuit_flying.json", "demo_circuit_standing.json", "monza_outline_wind.json"}) {
        SUBCASE(name) {
            const json g = ReadGolden(name);
            const ap::CarParams car = CarFrom(g);
            const ap::Environment env = EnvironmentFrom(g);
            const ap::TrackModel track = ap::LoadTrack(kRoot + "/" + g.at("track").get<std::string>());
            const ap::LapSolution lap = ap::SolveLap(car, track, env, Data().calibration, ConfigFrom(g));
            Checker c(name);
            CheckLap(c, lap, g, "");
            c.Finish();
        }
    }
}

TEST_CASE("demo_circuit_conditions_run.json: multi-lap run in changed conditions") {
    const json g = ReadGolden("demo_circuit_conditions_run.json");
    const ap::CarParams car = CarFrom(g);
    const ap::Environment env = EnvironmentFrom(g);
    const ap::TrackModel track = ap::LoadTrack(kRoot + "/" + g.at("track").get<std::string>());
    const ap::RunSolution run = ap::SolveRun(car, track, env, Data().calibration, ConfigFrom(g));
    Checker c("demo_circuit_conditions_run.json");
    c.Number(run.TotalTimeS(), g.at("total_time_s"), 0.0, kLapTimeAbs, "total_time_s");
    c.Int(run.FastestLapIndex(), g.at("fastest_lap_index").get<long long>(), "fastest_lap_index");
    const json& laps = g.at("lap_results");
    c.Int(static_cast<long long>(run.laps.size()), static_cast<long long>(laps.size()), "laps");
    for (size_t k = 0; k < std::min(run.laps.size(), laps.size()); ++k) {
        CheckLap(c, run.laps[k], laps[k], "lap_results[" + std::to_string(k) + "].");
    }
    c.Finish();
}

TEST_CASE("every golden file is covered") {
    // A new golden file needs a test here (the Python regression test has the same list).
    const std::vector<std::string> covered{
        "functions.json", "conditions.json", "demo_circuit_flying.json", "demo_circuit_standing.json",
        "demo_circuit_conditions_run.json", "monza_outline_wind.json"};
    std::set<std::string> on_disk;
    for (const auto& entry : std::filesystem::directory_iterator(kRoot + "/physics/golden")) {
        if (entry.path().extension() == ".json") on_disk.insert(entry.path().filename().string());
    }
    CHECK(on_disk == std::set<std::string>(covered.begin(), covered.end()));
}
