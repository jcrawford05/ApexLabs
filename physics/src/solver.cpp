#include "apex/physics/solver.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

#include "apex/physics/conditions.h"
#include "apex/physics/numeric.h"
#include "apex/physics/powertrain.h"
#include "apex/physics/tire.h"
#include "apex/physics/units.h"

namespace apex::physics {
namespace {

constexpr int kBisectionSteps = 60;
constexpr int kMaxPasses = 50;
constexpr double kConvergedMs = 1e-9;
constexpr double kInf = std::numeric_limits<double>::infinity();

using Cases = std::vector<StraightLineCase>;

// Node speeds for a flying lap: corner pass, forward pass, backward pass.
std::vector<double> FlyingProfile(const Cases& cases, const TrackGrid& grid) {
    const int n = grid.NSteps();
    const double ds = grid.ds_m;
    const std::vector<double>& kappa = grid.step_curvature;
    const CarParams& car = *cases[0].car;
    const double v_rev_limit = powertrain::GearSpeedLimit(car, powertrain::GearCount(car));

    // 1. Corner pass.
    std::vector<double> limit(n);
    for (int i = 0; i < n; ++i) {
        limit[i] = std::min(v_rev_limit, CornerSpeedLimit(cases[i], grid.NodeCurvature(i)));
    }
    const int start = static_cast<int>(std::min_element(limit.begin(), limit.end()) - limit.begin());
    std::vector<double> v = limit;

    // 2. Forward pass.
    for (int pass = 0; pass < kMaxPasses; ++pass) {
        const double before = v[start];
        for (int k = 0; k < n; ++k) {
            const int i = (start + k) % n;
            const int j = (i + 1) % n;
            const double v2 =
                v[i] * v[i] + 2.0 * MaxAcceleration(cases[i], v[i], kappa[i], grid.Grade(i)) * ds;
            v[j] = std::min(limit[j], std::sqrt(std::max(0.0, v2)));
        }
        if (std::fabs(v[start] - before) <= kConvergedMs) break;
    }

    // 3. Backward pass.
    const std::vector<double> forward = v;
    for (int pass = 0; pass < kMaxPasses; ++pass) {
        const double before = v[start];
        for (int k = 0; k < n; ++k) {
            const int j = static_cast<int>(PyIMod(start - k, n));
            const int i = static_cast<int>(PyIMod(j - 1, n));
            const double v2 =
                v[j] * v[j] + 2.0 * MaxDeceleration(cases[i], v[j], kappa[i], grid.Grade(i)) * ds;
            v[i] = std::min(forward[i], std::sqrt(v2));
        }
        if (std::fabs(v[start] - before) <= kConvergedMs) break;
    }
    return v;
}

// Node speeds from rest at the start line, never above the flying lap.
std::vector<double> StandingProfile(const Cases& cases, const TrackGrid& grid,
                                    const std::vector<double>& flying) {
    const int n = grid.NSteps();
    const double ds = grid.ds_m;
    std::vector<double> v{0.0};
    for (int i = 0; i < n; ++i) {
        const double v2 = v[i] * v[i] +
            2.0 * MaxAcceleration(cases[i], v[i], grid.step_curvature[i], grid.Grade(i)) * ds;
        v.push_back(std::min(flying[(i + 1) % n], std::sqrt(std::max(0.0, v2))));
    }
    return v;
}

LapSolution BuildSolution(const Cases& cases, const TrackModel& track, const TrackGrid& grid,
                          const std::vector<double>& v, bool standing_start, const Environment& env,
                          double fuel_kg) {
    const CarParams& car = *cases[0].car;
    const double m = cases[0].mass.total_kg;
    const ConditionsCalibration& cc = cases[0].cal->conditions;
    const int n = grid.NSteps();
    const double ds = grid.ds_m;
    const double idle_omega = car.power_unit.torque_curve.front().first;

    LapSolution lap;
    lap.ds_m = ds;
    lap.standing_start = standing_start;
    lap.time_s.push_back(0.0);
    for (int i = 0; i < n; ++i) {
        const StraightLineCase& c = cases[i];
        const double v0 = v[i], v1 = v[i + 1], kappa = grid.step_curvature[i];
        const double slope = SlopeForce(c, grid.Grade(i));
        const double a = (v1 * v1 - v0 * v0) / (2.0 * ds);
        lap.time_s.push_back(lap.time_s.back() + 2.0 * ds / (v0 + v1));
        const int gear = powertrain::SelectGear(car, v0);

        double resist = ResistanceForce(c, v0);
        double force = powertrain::EffectiveMass(car, m, gear) * a + resist + slope;
        if (force >= 0.0) {
            const double available = powertrain::DriveForce(car, v0);
            lap.drive_force_n.push_back(force);
            lap.brake_force_n.push_back(0.0);
            lap.throttle.push_back(available > 0.0 ? std::min(1.0, force / available) : 0.0);
            lap.brake.push_back(0.0);
        } else {
            resist = ResistanceForce(c, v1);
            const int gear_1 = powertrain::SelectGear(car, v1);
            force = std::max(0.0, -(powertrain::EffectiveMass(car, m, gear_1) * a + resist + slope));
            const double available = MaxBrakeForce(c, v1, kappa, grid.Grade(i));
            lap.drive_force_n.push_back(0.0);
            lap.brake_force_n.push_back(force);
            lap.throttle.push_back(0.0);
            lap.brake.push_back(available > 0.0 ? std::min(1.0, force / available) : 1.0);
        }

        lap.a_x_m_s2.push_back(a);
        lap.a_y_m_s2.push_back(v0 * v0 * kappa);
        lap.gear.push_back(gear);
        lap.engine_omega_rad_s.push_back(std::max(idle_omega, powertrain::EngineSpeed(car, v0, gear)));
        lap.resistance_force_n.push_back(resist);
        lap.downforce_n.push_back(aero::Downforce(*c.aero_table, c.AirSpeed(v0)));
        lap.tire_temp_k.push_back(
            conditions::TireTemperatureK(car.tire, env, cc, a, lap.a_y_m_s2.back()));
    }

    const size_t segment_count = track.segments.size();
    lap.segment_times_s.assign(segment_count, 0.0);
    lap.segment_min_speed_m_s.assign(segment_count, kInf);
    lap.segment_peak_brake_m_s2.assign(segment_count, 0.0);
    std::map<int, double> sector_times;
    for (int i = 0; i < n; ++i) {
        const int seg = grid.step_segment[i];
        const double dt = lap.time_s[i + 1] - lap.time_s[i];
        lap.segment_times_s[seg] += dt;
        lap.segment_min_speed_m_s[seg] = std::min({lap.segment_min_speed_m_s[seg], v[i], v[i + 1]});
        if (lap.brake_force_n[i] > 0.0) {
            lap.segment_peak_brake_m_s2[seg] = std::max(lap.segment_peak_brake_m_s2[seg], -lap.a_x_m_s2[i]);
        }
        sector_times[grid.step_sector[i]] += dt;
    }

    const int top_node = static_cast<int>(std::max_element(v.begin(), v.end()) - v.begin());
    for (int i = 0; i <= n; ++i) lap.distance_m.push_back(i * ds);
    lap.speed_m_s = v;
    lap.segment = grid.step_segment;
    lap.sector = grid.step_sector;
    lap.lap_time_s = lap.time_s.back();
    for (const auto& [sector, t] : sector_times) lap.sector_times_s.push_back(t);
    lap.top_speed_m_s = v[top_node];
    lap.top_speed_at_m = top_node * ds;
    lap.fuel_kg = fuel_kg;
    lap.grip_factor = cases[0].grip_scale;
    return lap;
}

LapSolution SolveOnGrid(const CarParams& car, const TrackModel& track, const TrackGrid& grid,
                        const Environment& env, const Calibration& cal, double fuel_kg,
                        bool standing_start, int lap_index) {
    const StraightLineCase c = MakeCase(car, env, cal, fuel_kg, lap_index);
    const Cases cases = StepCases(c, grid, env);
    const std::vector<double> flying = FlyingProfile(cases, grid);
    std::vector<double> nodes;
    if (standing_start) {
        nodes = StandingProfile(cases, grid, flying);
    } else {
        nodes = flying;
        nodes.push_back(flying[0]);
    }
    return BuildSolution(cases, track, grid, nodes, standing_start, env, fuel_kg);
}

}  // namespace

// ------------------------------------------------------------- grip limits

double NormalLoad(const StraightLineCase& c, double v) {
    return c.mass.total_kg * units::kG + aero::Downforce(*c.aero_table, c.AirSpeed(v));
}

double CornerSpeedLimit(const StraightLineCase& c, double curvature) {
    if (curvature <= 0.0) return kInf;
    const double m = c.mass.total_kg;
    auto excess = [&](double v) { return m * v * v * curvature - loads::GripCapacity(c, v); };
    double v_high = std::max(0.0, c.aero_table->VMaxMs() - c.headwind_m_s);
    if (excess(v_high) <= 0.0) return kInf;
    double v_low = 0.0;
    for (int i = 0; i < kBisectionSteps; ++i) {
        const double v_mid = 0.5 * (v_low + v_high);
        if (excess(v_mid) > 0.0) {
            v_high = v_mid;
        } else {
            v_low = v_mid;
        }
    }
    return 0.5 * (v_low + v_high);
}

double LateralUse(const StraightLineCase& c, double v, double curvature) {
    if (curvature <= 0.0) return 0.0;
    const double demand = c.mass.total_kg * v * v * curvature;
    return std::min(1.0, demand / loads::GripCapacity(c, v));
}

double MaxAcceleration(const StraightLineCase& c, double v, double curvature, double grade) {
    const double grip_left = tire::LongitudinalFraction(LateralUse(c, v, curvature));
    const double drive =
        std::min(powertrain::DriveForce(*c.car, v), TractionLimit(c, v, grip_left, grade));
    const int gear = powertrain::SelectGear(*c.car, v);
    return (drive - ResistanceForce(c, v) - SlopeForce(c, grade)) /
        powertrain::EffectiveMass(*c.car, c.mass.total_kg, gear);
}

braking::BrakeState SolverBrakeState(const StraightLineCase& c, double v, double curvature,
                                     double bias_front, double grade) {
    const double grip_left = tire::LongitudinalFraction(LateralUse(c, v, curvature));
    const double retarding = ResistanceForce(c, v) + SlopeForce(c, grade);
    return braking::ComputeBrakeState(c, v, retarding, grip_left, bias_front);
}

double MaxBrakeForce(const StraightLineCase& c, double v, double curvature, double grade) {
    return SolverBrakeState(c, v, curvature, -1.0, grade).force_n;
}

double MaxDeceleration(const StraightLineCase& c, double v, double curvature, double grade) {
    return (MaxBrakeForce(c, v, curvature, grade) + ResistanceForce(c, v) + SlopeForce(c, grade)) /
        c.mass.total_kg;
}

// ----------------------------------------------------------------- solving

std::vector<StraightLineCase> StepCases(const StraightLineCase& c, const TrackGrid& grid,
                                        const Environment& env) {
    const int n = grid.NSteps();
    if (env.wind_speed_m_s == 0.0 || grid.step_heading_rad.empty()) return Cases(n, c);
    Cases cases;
    cases.reserve(n);
    for (double heading : grid.step_heading_rad) {
        StraightLineCase step = c;
        step.headwind_m_s = conditions::HeadwindMs(env, c.cal->conditions, heading);
        cases.push_back(step);
    }
    return cases;
}

LapSolution SolveLap(const CarParams& car, const TrackModel& track, const Environment& env,
                     const Calibration& cal, const SolverConfig& config) {
    const TrackGrid grid = Discretise(track, config.ds_m);
    return SolveOnGrid(car, track, grid, env, cal, config.start_fuel_kg, config.standing_start, 0);
}

RunSolution SolveRun(const CarParams& car, const TrackModel& track, const Environment& env,
                     const Calibration& cal, const SolverConfig& config) {
    const TrackGrid grid = Discretise(track, config.ds_m);
    RunSolution run;
    const int laps = std::max(1, config.laps);
    for (int k = 0; k < laps; ++k) {
        const double fuel =
            conditions::FuelAfterLaps(config.start_fuel_kg, cal.conditions, grid.LengthM(), k);
        run.laps.push_back(
            SolveOnGrid(car, track, grid, env, cal, fuel, config.standing_start && k == 0, k));
    }
    return run;
}

// --------------------------------------------------------------- telemetry

Telemetry Resample(const LapSolution& solution, double spacing_m) {
    const int n = static_cast<int>(solution.a_x_m_s2.size());
    const double length = solution.ds_m * n;
    const long long count = std::max<long long>(1, PyRound(length / spacing_m));
    Telemetry t;
    t.spacing_m = spacing_m;
    for (long long k = 0; k < count; ++k) {
        const double s = k * spacing_m;
        const int step = std::min(n - 1, static_cast<int>(s / solution.ds_m));
        const double frac = s / solution.ds_m - step;
        const double v0 = solution.speed_m_s[step], v1 = solution.speed_m_s[step + 1];
        t.distance_m.push_back(s);
        t.speed_m_s.push_back(v0 + frac * (v1 - v0));
        t.throttle.push_back(solution.throttle[step]);
        t.brake.push_back(solution.brake[step]);
        t.tire_temp_k.push_back(solution.tire_temp_k[step]);
    }
    return t;
}

}  // namespace apex::physics
