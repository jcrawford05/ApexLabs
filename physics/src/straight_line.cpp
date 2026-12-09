#include "apex/physics/straight_line.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "apex/physics/conditions.h"
#include "apex/physics/powertrain.h"
#include "apex/physics/tire.h"
#include "apex/physics/units.h"

namespace apex::physics {

StraightLineCase MakeCase(const CarParams& car, const Environment& env, const Calibration& cal,
                          double fuel_kg, int lap_index) {
    const ConditionsCalibration& cc = cal.conditions;
    StraightLineCase c;
    c.car = &car;
    c.mass = ComputeMassProperties(car, fuel_kg);
    c.rho = atmosphere::EnvironmentAirDensity(env);
    c.cal = &cal;
    c.ambient_pressure_pa = env.sea_level_pressure_pa;
    c.grip_scale = conditions::GripFactor(car, env, cc, lap_index);
    c.brake_force_scale = conditions::BrakeForceFactor(car, cc);
    c.drag_scale = conditions::DragFactor(car, cc);
    c.floor_scale = conditions::FloorFactor(cc, env);
    const double v_max =
        1.1 * powertrain::GearSpeedLimit(car, powertrain::GearCount(car));
    c.aero_table = std::make_shared<aero::AeroTable>(car, c.rho, v_max, c.drag_scale, c.floor_scale);
    return c;
}

double SlopeForce(const StraightLineCase& c, double grade) {
    return c.mass.total_kg * units::kG * grade / std::sqrt(1.0 + grade * grade);
}

double TractionLimit(const StraightLineCase& c, double v, double grip_left, double grade) {
    const int gear = powertrain::SelectGear(*c.car, v);
    const double m_eff = powertrain::EffectiveMass(*c.car, c.mass.total_kg, gear);
    const double resist = ResistanceForce(c, v) + SlopeForce(c, grade);
    return loads::TractionLimit(c, v, resist, m_eff, grip_left);
}

double ResistanceForce(const StraightLineCase& c, double v) {
    const double v_air = c.AirSpeed(v);
    const aero::AeroState state = c.aero_table->At(v_air);
    const double q = 0.5 * c.rho * v_air * v_air;
    const double normal_load = c.mass.total_kg * units::kG + q * state.Cla();
    return q * state.cda + resistance::RollingResistanceForce(*c.cal, v, normal_load);
}

double NetForce(const StraightLineCase& c, double v) {
    const double drive = std::min(powertrain::DriveForce(*c.car, v), TractionLimit(c, v));
    return drive - ResistanceForce(c, v);
}

double Acceleration(const StraightLineCase& c, double v) {
    const int gear = powertrain::SelectGear(*c.car, v);
    return NetForce(c, v) / powertrain::EffectiveMass(*c.car, c.mass.total_kg, gear);
}

double TopSpeed(const StraightLineCase& c, std::string* limit) {
    const double v_gearing = powertrain::GearSpeedLimit(*c.car, powertrain::GearCount(*c.car));
    const double step = 0.05;
    double v = step;
    while (v < v_gearing) {
        if (NetForce(c, v) <= 0.0) {
            double lo = v - step, hi = v;
            for (int i = 0; i < 60; ++i) {
                const double mid = 0.5 * (lo + hi);
                if (NetForce(c, mid) > 0.0) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }
            if (limit) *limit = "power";
            return 0.5 * (lo + hi);
        }
        v += step;
    }
    if (limit) *limit = "gearing";
    return v_gearing;
}

// ------------------------------------------------------------------- loads

namespace loads {
namespace {
constexpr int kTractionIterations = 40;
constexpr double kTractionToleranceN = 1e-9;

double AxleGrip(const StraightLineCase& c, double gauge_pa, double load_n) {
    const double pressure = units::GaugeToAbs(gauge_pa, c.ambient_pressure_pa);
    const double mu = tire::FrictionCoefficient(c.car->tire, pressure, 0.5 * load_n);
    return c.grip_scale * mu * load_n;
}
}  // namespace

double TransferN(const StraightLineCase& c, double a_x) {
    const Chassis& chassis = c.car->chassis;
    return c.mass.total_kg * a_x * chassis.cg_height_m / chassis.wheelbase_m;
}

void AxleLoads(const StraightLineCase& c, double v, double a_x, double* front, double* rear) {
    double front_down = 0.0, rear_down = 0.0;
    aero::AxleDownforce(*c.aero_table, c.AirSpeed(v), &front_down, &rear_down);
    const double dF = TransferN(c, a_x);
    const double f = c.mass.StaticFrontLoadN() + front_down - dF;
    const double r = c.mass.StaticRearLoadN() + rear_down + dF;
    *front = std::max(0.0, f);
    *rear = std::max(0.0, r);
}

double FrontAxleGrip(const StraightLineCase& c, double load_n) {
    return AxleGrip(c, c.car->setup.pressure_front_pa, load_n);
}

double RearAxleGrip(const StraightLineCase& c, double load_n) {
    return AxleGrip(c, c.car->setup.pressure_rear_pa, load_n);
}

double GripCapacity(const StraightLineCase& c, double v, double a_x) {
    double front = 0.0, rear = 0.0;
    AxleLoads(c, v, a_x, &front, &rear);
    return FrontAxleGrip(c, front) + RearAxleGrip(c, rear);
}

double TractionLimit(const StraightLineCase& c, double v, double resistance_n,
                     double effective_mass_kg, double grip_left) {
    double front_down = 0.0, rear_down = 0.0;
    aero::AxleDownforce(*c.aero_table, c.AirSpeed(v), &front_down, &rear_down);
    const double stat = c.mass.StaticRearLoadN() + rear_down;
    const Chassis& chassis = c.car->chassis;
    const double k = c.mass.total_kg * chassis.cg_height_m /
        (chassis.wheelbase_m * effective_mass_kg);

    double force = grip_left * RearAxleGrip(c, stat);
    for (int i = 0; i < kTractionIterations; ++i) {
        const double load = std::max(0.0, stat + k * (force - resistance_n));
        const double next = grip_left * RearAxleGrip(c, load);
        if (std::fabs(next - force) <= kTractionToleranceN) return next;
        force = next;
    }
    return force;
}
}  // namespace loads

// ----------------------------------------------------------------- braking

namespace braking {
namespace {
constexpr int kBrakeIterations = 60;
constexpr double kBrakeToleranceN = 1e-9;
constexpr double kBalanceTolerance = 0.015;
}  // namespace

BrakeState ComputeBrakeState(const StraightLineCase& c, double v, double resistance_n,
                             double grip_left, double bias_front) {
    const double beta = bias_front < 0.0 ? c.car->setup.brake_bias_front : bias_front;
    const double mass = c.mass.total_kg;
    const double inf = std::numeric_limits<double>::infinity();

    struct Limits {
        double by_front, by_rear, front_load, rear_load;
    };
    auto limits = [&](double force) {
        const double a_x = -(force + resistance_n) / mass;
        Limits l{};
        loads::AxleLoads(c, v, a_x, &l.front_load, &l.rear_load);
        const double front = grip_left * loads::FrontAxleGrip(c, l.front_load);
        const double rear = grip_left * loads::RearAxleGrip(c, l.rear_load);
        l.by_front = beta > 0.0 ? front / beta : inf;
        l.by_rear = beta < 1.0 ? rear / (1.0 - beta) : inf;
        return l;
    };

    double force = 0.0;
    for (int i = 0; i < kBrakeIterations; ++i) {
        const Limits l = limits(force);
        const double next = c.brake_force_scale * std::min(l.by_front, l.by_rear);
        if (std::fabs(next - force) <= kBrakeToleranceN) {
            force = next;
            break;
        }
        force = next;
    }
    const Limits l = limits(force);
    BrakeState s;
    s.force_n = force;
    s.front_force_n = beta * force;
    s.rear_force_n = (1.0 - beta) * force;
    s.front_load_n = l.front_load;
    s.rear_load_n = l.rear_load;
    s.limiting_axle = l.by_front <= l.by_rear ? "front" : "rear";
    return s;
}

std::string Balance(const BrakeState& state, double bias_front) {
    const double ideal = state.IdealBiasFront();
    if (bias_front > ideal + kBalanceTolerance) return "front lock";
    if (bias_front < ideal - kBalanceTolerance) return "rear lock";
    return "balanced";
}
}  // namespace braking

}  // namespace apex::physics
