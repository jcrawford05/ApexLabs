#include "apex/physics/tire.h"

#include <algorithm>
#include <cmath>

#include "apex/physics/units.h"

namespace apex::physics {

namespace tire {
namespace {
constexpr double kMinLoadFactor = 0.1;
constexpr double kMinPressureFactor = 0.1;
}  // namespace

double PressureFactor(const TireCompound& tire, double pressure_abs_pa) {
    const double error = pressure_abs_pa - tire.optimal_pressure_pa;
    return std::max(kMinPressureFactor, 1.0 - tire.pressure_loss_per_pa2 * error * error);
}

double LoadFactor(const TireCompound& tire, double load_n) {
    const double excess = (load_n - tire.reference_load_n) / tire.reference_load_n;
    return std::max(kMinLoadFactor, 1.0 - tire.load_sensitivity * excess);
}

double FrictionCoefficient(const TireCompound& tire, double pressure_abs_pa, double load_n) {
    return tire.peak_grip_coeff * PressureFactor(tire, pressure_abs_pa) * LoadFactor(tire, load_n);
}

double LongitudinalFraction(double lateral_use) {
    return std::pow(std::max(0.0, 1.0 - lateral_use * lateral_use), 0.5);
}
}  // namespace tire

namespace resistance {
double RollingResistanceCoeff(const Calibration& cal, double v) {
    return cal.c_rr0 + cal.c_rr2_s2_per_m2 * v * v;
}

double RollingResistanceForce(const Calibration& cal, double v, double normal_load_n) {
    return RollingResistanceCoeff(cal, v) * normal_load_n;
}
}  // namespace resistance

namespace atmosphere {
namespace {
constexpr double kRDryAir = 287.05;
constexpr double kRWaterVapor = 461.495;
}  // namespace

double SaturationVaporPressurePa(double temp_k) {
    const double t_c = units::KToC(temp_k);
    return 100.0 * 6.1094 * std::exp(17.625 * t_c / (t_c + 243.04));
}

double AirDensity(double pressure_pa, double temp_k, double relative_humidity) {
    const double e = relative_humidity * SaturationVaporPressurePa(temp_k);
    return (pressure_pa - e) / (kRDryAir * temp_k) + e / (kRWaterVapor * temp_k);
}

double EnvironmentAirDensity(const Environment& env) {
    return AirDensity(env.sea_level_pressure_pa, env.air_temp_k, env.relative_humidity);
}
}  // namespace atmosphere

}  // namespace apex::physics
