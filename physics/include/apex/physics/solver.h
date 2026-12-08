// C8. Cornering limit and the three-pass quasi-steady-state lap solver
// (port of apexphys/solver.py), multi-lap runs and telemetry resampling.
//
// Deterministic and stateless: the same inputs always give the same output.
#pragma once

#include <vector>

#include "apex/physics/straight_line.h"
#include "apex/physics/track.h"
#include "apex/physics/types.h"

namespace apex::physics {

double NormalLoad(const StraightLineCase& c, double v);
double CornerSpeedLimit(const StraightLineCase& c, double curvature);  // +inf if not grip limited
double LateralUse(const StraightLineCase& c, double v, double curvature);
double MaxAcceleration(const StraightLineCase& c, double v, double curvature, double grade = 0.0);
braking::BrakeState SolverBrakeState(const StraightLineCase& c, double v, double curvature,
                                     double bias_front = -1.0, double grade = 0.0);
double MaxBrakeForce(const StraightLineCase& c, double v, double curvature, double grade = 0.0);
double MaxDeceleration(const StraightLineCase& c, double v, double curvature, double grade = 0.0);

// One case per step with each step's headwind (all the same without wind or outline).
std::vector<StraightLineCase> StepCases(const StraightLineCase& c, const TrackGrid& grid,
                                        const Environment& env);

// The first lap of a run (config.laps is ignored).
LapSolution SolveLap(const CarParams& car, const TrackModel& track, const Environment& env,
                     const Calibration& cal, const SolverConfig& config);

// config.laps laps (at least one): lap k carries the fuel left after k laps,
// k laps of tire wear and k laps of track evolution. Only lap 0 of a
// standing-start run starts from rest.
RunSolution SolveRun(const CarParams& car, const TrackModel& track, const Environment& env,
                     const Calibration& cal, const SolverConfig& config);

// A lap resampled every spacing_m from the start line.
struct Telemetry {
    double spacing_m = 0.0;
    std::vector<double> distance_m;
    std::vector<double> speed_m_s;
    std::vector<double> throttle;
    std::vector<double> brake;
    std::vector<double> tire_temp_k;
};

Telemetry Resample(const LapSolution& solution, double spacing_m);

}  // namespace apex::physics
