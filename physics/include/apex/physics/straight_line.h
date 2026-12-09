// The car at one fuel load and the straight-line forces (port of
// apexphys/straight_line.py), plus C3 axle loads (loads.py) and C7 braking
// (braking.py), which work on the same case.
#pragma once

#include <algorithm>
#include <memory>
#include <string>

#include "apex/physics/aero.h"
#include "apex/physics/mass.h"
#include "apex/physics/types.h"

namespace apex::physics {

// The Python StraightLineCase. Holds pointers: the car and calibration must
// outlive it. Copies share the aero table (the per-step wind copies).
struct StraightLineCase {
    const CarParams* car = nullptr;
    MassProperties mass;
    double rho = 0.0;
    const Calibration* cal = nullptr;
    double ambient_pressure_pa = 0.0;
    // Track-condition factors (conditions.h); 1 and 0 change nothing.
    double grip_scale = 1.0;
    double brake_force_scale = 1.0;
    double drag_scale = 1.0;
    double floor_scale = 1.0;
    double headwind_m_s = 0.0;
    std::shared_ptr<const aero::AeroTable> aero_table;

    double AirSpeed(double v) const { return std::max(0.0, v + headwind_m_s); }
};

// lap_index 0 is the first lap; later laps add tire wear and track evolution.
StraightLineCase MakeCase(const CarParams& car, const Environment& env, const Calibration& cal,
                          double fuel_kg, int lap_index = 0);

double SlopeForce(const StraightLineCase& c, double grade);
double TractionLimit(const StraightLineCase& c, double v, double grip_left = 1.0,
                     double grade = 0.0);
double ResistanceForce(const StraightLineCase& c, double v);
double NetForce(const StraightLineCase& c, double v);
double Acceleration(const StraightLineCase& c, double v);
// Top speed in m/s; *limit is set to "power" or "gearing".
double TopSpeed(const StraightLineCase& c, std::string* limit);

namespace loads {
double TransferN(const StraightLineCase& c, double a_x);
void AxleLoads(const StraightLineCase& c, double v, double a_x, double* front, double* rear);
double FrontAxleGrip(const StraightLineCase& c, double load_n);
double RearAxleGrip(const StraightLineCase& c, double load_n);
double GripCapacity(const StraightLineCase& c, double v, double a_x = 0.0);
double TractionLimit(const StraightLineCase& c, double v, double resistance_n,
                     double effective_mass_kg, double grip_left = 1.0);
}  // namespace loads

namespace braking {
struct BrakeState {
    double force_n = 0.0;
    double front_force_n = 0.0;
    double rear_force_n = 0.0;
    double front_load_n = 0.0;
    double rear_load_n = 0.0;
    std::string limiting_axle;  // "front" or "rear"

    double IdealBiasFront() const {
        const double total = front_load_n + rear_load_n;
        return total > 0.0 ? front_load_n / total : 0.5;
    }
};

// bias_front < 0 means the car's setup bias.
BrakeState ComputeBrakeState(const StraightLineCase& c, double v, double resistance_n,
                             double grip_left = 1.0, double bias_front = -1.0);
std::string Balance(const BrakeState& state, double bias_front);
}  // namespace braking

}  // namespace apex::physics
