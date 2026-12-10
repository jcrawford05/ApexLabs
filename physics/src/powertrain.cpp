#include "apex/physics/powertrain.h"

#include <algorithm>
#include <cmath>

namespace apex::physics::powertrain {

double EngineTorque(const PowerUnit& pu, double omega) {
    const auto& curve = pu.torque_curve;
    if (omega > pu.max_omega_rad_s) return 0.0;
    if (omega <= curve.front().first) return curve.front().second;
    for (size_t i = 0; i + 1 < curve.size(); ++i) {
        const double w0 = curve[i].first, t0 = curve[i].second;
        const double w1 = curve[i + 1].first, t1 = curve[i + 1].second;
        if (omega <= w1) return t0 + (t1 - t0) * (omega - w0) / (w1 - w0);
    }
    return curve.back().second;
}

double MapScale(const CarParams& car) { return car.power_unit.map_scales.at(car.setup.power_map); }

double PeakPower(const CarParams& car) {
    double best = 0.0;
    bool first = true;
    for (const auto& [w, t] : car.power_unit.torque_curve) {
        const double p = w * t;
        if (first || p > best) best = p;
        first = false;
    }
    return MapScale(car) * best;
}

int GearCount(const CarParams& car) { return static_cast<int>(car.power_unit.gear_ratios.size()); }

double TotalRatio(const CarParams& car, int gear) {
    return car.power_unit.gear_ratios[gear - 1] * car.setup.final_drive;
}

double EngineSpeed(const CarParams& car, double v, int gear) {
    return v * TotalRatio(car, gear) / car.chassis.tire_radius_m;
}

double GearSpeedLimit(const CarParams& car, int gear) {
    return car.power_unit.max_omega_rad_s * car.chassis.tire_radius_m / TotalRatio(car, gear);
}

int SelectGear(const CarParams& car, double v) {
    const double shift_omega = std::min(car.setup.shift_omega_rad_s, car.power_unit.max_omega_rad_s);
    for (int gear = 1; gear < GearCount(car); ++gear) {
        if (EngineSpeed(car, v, gear) <= shift_omega) return gear;
    }
    return GearCount(car);
}

double GearForce(const CarParams& car, double v, int gear) {
    const double torque = MapScale(car) * EngineTorque(car.power_unit, EngineSpeed(car, v, gear));
    return torque * TotalRatio(car, gear) * car.power_unit.driveline_efficiency /
        car.chassis.tire_radius_m;
}

double DriveForce(const CarParams& car, double v) { return GearForce(car, v, SelectGear(car, v)); }

double ForceEnvelope(const CarParams& car, double v) {
    double best = GearForce(car, v, 1);
    for (int gear = 2; gear <= GearCount(car); ++gear) {
        const double f = GearForce(car, v, gear);
        if (f > best) best = f;
    }
    return best;
}

double EffectiveMass(const CarParams& car, double mass_kg, int gear) {
    const PowerUnit& pu = car.power_unit;
    const double rotating = pu.wheel_inertia_total_kg_m2 +
        pu.engine_inertia_kg_m2 * std::pow(TotalRatio(car, gear), 2.0) * pu.driveline_efficiency;
    return mass_kg + rotating / std::pow(car.chassis.tire_radius_m, 2.0);
}

}  // namespace apex::physics::powertrain
