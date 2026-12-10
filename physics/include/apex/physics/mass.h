// C1. Mass, CG and weight distribution (port of apexphys/mass.py).
#pragma once

#include "apex/physics/types.h"
#include "apex/physics/units.h"

namespace apex::physics {

struct MassProperties {
    double dry_parts_kg = 0.0;  // parts + driver + user ballast
    double min_mass_kg = 0.0;  // era minimum without fuel; 0 when none
    double mandatory_ballast_kg = 0.0;
    double overweight_kg = 0.0;
    double fuel_kg = 0.0;
    double total_kg = 0.0;
    double wheelbase_m = 1.0;
    double x_cg_m = 0.0;  // CG behind the front axle

    double CarMassKg() const { return total_kg - fuel_kg; }
    double FrontFraction() const { return 1.0 - x_cg_m / wheelbase_m; }
    double StaticFrontLoadN() const { return total_kg * units::kG * FrontFraction(); }
    double StaticRearLoadN() const { return total_kg * units::kG * (1.0 - FrontFraction()); }
};

MassProperties ComputeMassProperties(const CarParams& car, double fuel_kg);

}  // namespace apex::physics
