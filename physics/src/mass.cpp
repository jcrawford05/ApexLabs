#include "apex/physics/mass.h"

#include <algorithm>
#include <utility>
#include <vector>

#include "apex/physics/numeric.h"

namespace apex::physics {

MassProperties ComputeMassProperties(const CarParams& car, double fuel_kg) {
    const Chassis& chassis = car.chassis;
    const PositionFrac& pos = chassis.position_frac;
    const double driver_kg =
        std::max(chassis.driver_mass_kg, car.era.Number("min_driver_mass").value_or(0.0));

    // (mass, position as a fraction of the wheelbase behind the front axle)
    std::vector<std::pair<double, double>> parts = {
        {chassis.mass_kg, pos.base},
        {driver_kg, pos.driver},
        {car.power_unit.mass_kg, pos.engine},
        {car.tire.mass_kg, pos.tires},
        {car.brakes.mass_kg, pos.brakes},
        {car.aero.mass_kg, pos.aero},
        // A ballast "front %" of f is a position of (1 - f) wheelbases.
        {car.setup.ballast_kg, 1.0 - car.setup.ballast_front_frac},
    };
    PySum dry;
    for (const auto& part : parts) dry.Add(part.first);
    const double dry_parts_kg = dry.Result();

    // "724 kg plus the Nominal Tyre Mass" (FIA C4.1).
    double min_mass_kg = 0.0;
    if (const auto rule = car.era.Number("min_mass_no_fuel")) {
        min_mass_kg = *rule + car.tire.mass_kg;
    }
    const double mandatory = std::max(0.0, min_mass_kg - dry_parts_kg);
    const double overweight = min_mass_kg != 0.0 ? std::max(0.0, dry_parts_kg - min_mass_kg) : 0.0;

    parts.emplace_back(mandatory, pos.mandatory_ballast);
    parts.emplace_back(fuel_kg, pos.fuel);
    PySum total, moment;
    for (const auto& part : parts) total.Add(part.first);
    for (const auto& part : parts) moment.Add(part.first * part.second);
    const double total_kg = total.Result();
    const double x_cg_frac = moment.Result() / total_kg;

    MassProperties m;
    m.dry_parts_kg = dry_parts_kg;
    m.min_mass_kg = min_mass_kg;
    m.mandatory_ballast_kg = mandatory;
    m.overweight_kg = overweight;
    m.fuel_kg = fuel_kg;
    m.total_kg = total_kg;
    m.wheelbase_m = chassis.wheelbase_m;
    m.x_cg_m = x_cg_frac * chassis.wheelbase_m;
    return m;
}

}  // namespace apex::physics
