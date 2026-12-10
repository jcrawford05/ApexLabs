// C4. Tire grip (port of apexphys/tire.py), C6 rolling resistance
// (resistance.py) and the air density of C2 (atmosphere.py).
#pragma once

#include "apex/physics/types.h"

namespace apex::physics {

namespace tire {
double PressureFactor(const TireCompound& tire, double pressure_abs_pa);
double LoadFactor(const TireCompound& tire, double load_n);
double FrictionCoefficient(const TireCompound& tire, double pressure_abs_pa, double load_n);
// Share of the grip left for braking or traction (friction ellipse).
double LongitudinalFraction(double lateral_use);
}  // namespace tire

namespace resistance {
double RollingResistanceCoeff(const Calibration& cal, double v);
double RollingResistanceForce(const Calibration& cal, double v, double normal_load_n);
}  // namespace resistance

namespace atmosphere {
double SaturationVaporPressurePa(double temp_k);
double AirDensity(double pressure_pa, double temp_k, double relative_humidity);
double EnvironmentAirDensity(const Environment& env);
}  // namespace atmosphere

}  // namespace apex::physics
