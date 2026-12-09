#include "apex/physics/aero.h"

#include <algorithm>
#include <cmath>

#include "apex/physics/units.h"

namespace apex::physics::aero {
namespace {

constexpr int kMaxIterations = 200;
constexpr double kToleranceM = 1e-10;
constexpr double kDamping = 0.7;
constexpr double kMinRideHeightM = 0.001;
constexpr double kTableStepMs = 0.5;
constexpr double kWingMinHeightFraction = 0.4;

AeroState Evaluate(const CarParams& car, double h_front_m, double h_rear_m,
                   double drag_scale, double floor_scale) {
    const AeroPackage& pkg = car.aero;
    const CarSetup& setup = car.setup;
    const double rake = std::atan((h_rear_m - h_front_m) / car.chassis.wheelbase_m);

    const double cl_fw = WingLiftCoefficient(pkg.front_wing, setup.front_wing_rad, h_front_m);
    const double cl_rw = WingLiftCoefficient(pkg.rear_wing, setup.rear_wing_rad, h_rear_m);
    const double cl_fl = floor_scale * EraFloorScale(car) * pkg.floor.cl_ref *
        FloorCurve(pkg.floor, h_front_m, rake);

    const double cda = drag_scale *
        (pkg.body_drag_area_m2 +
         pkg.front_wing.area_m2 * WingDragCoefficient(pkg.front_wing, cl_fw) +
         pkg.rear_wing.area_m2 * WingDragCoefficient(pkg.rear_wing, cl_rw) +
         pkg.floor.area_m2 * (pkg.floor.cd0 + pkg.floor.drag_k * cl_fl * cl_fl));
    const double cla_fl = pkg.floor.area_m2 * cl_fl;

    AeroState s;
    s.cla_front_wing = pkg.front_wing.area_m2 * cl_fw;
    s.cla_rear_wing = pkg.rear_wing.area_m2 * cl_rw;
    s.cla_floor = cla_fl;
    s.cla_floor_front = pkg.floor.aero_balance_front * cla_fl;
    s.cda = cda;
    s.h_front_m = h_front_m;
    s.h_rear_m = h_rear_m;
    s.stall_margin_m = h_front_m - pkg.floor.stall_height_m;
    return s;
}

double Q(const AeroTable& table, double v_air) { return 0.5 * table.Rho() * v_air * v_air; }

}  // namespace

double WingLiftCoefficient(const Wing& wing, double alpha_rad, double height_m) {
    const double slope = wing.lift_slope_per_rad /
        (1.0 + wing.lift_slope_per_rad / (units::kPi * wing.aspect_ratio));
    double cl = slope * (std::min(alpha_rad, wing.stall_angle_rad) - wing.zero_lift_angle_rad);
    if (wing.ref_height_m > 0.0) {
        const double lowest = kWingMinHeightFraction * wing.ref_height_m;
        const double lost = (wing.ref_height_m - std::max(height_m, lowest)) / wing.ref_height_m;
        cl *= 1.0 + wing.ground_effect_gain * lost;
    }
    return cl;
}

double WingDragCoefficient(const Wing& wing, double cl) {
    return wing.cd0 + cl * cl / (units::kPi * wing.efficiency * wing.aspect_ratio);
}

double FloorCurve(const Floor& floor, double height_m, double rake_rad) {
    const double lost = (floor.ref_height_m - std::max(height_m, floor.peak_height_m)) /
        floor.ref_height_m;
    const double rise = 1.0 + floor.ground_effect_gain * lost;
    const double low = floor.stall_height_m - floor.collapse_width_m;
    double stall;
    if (height_m >= floor.stall_height_m) {
        stall = 1.0;
    } else if (height_m <= low) {
        stall = 0.0;
    } else {
        const double x = (height_m - low) / floor.collapse_width_m;
        stall = x * x * (3.0 - 2.0 * x);
    }
    const double rake =
        std::max(0.0, 1.0 + floor.rake_gain_per_rad * (rake_rad - floor.ref_rake_rad));
    return rise * stall * rake;
}

double EraFloorScale(const CarParams& car) {
    return car.era.Number("floor_cl_scale").value_or(1.0);
}

AeroState StaticState(const CarParams& car) {
    return Evaluate(car, car.setup.front_ride_height_m, car.setup.rear_ride_height_m, 1.0, 1.0);
}

AeroState SolveState(const CarParams& car, double rho, double v_air, double drag_scale,
                     double floor_scale) {
    const CarSetup& setup = car.setup;
    const Chassis& chassis = car.chassis;
    const double q = 0.5 * rho * v_air * v_air;
    double h_f = setup.front_ride_height_m;
    double h_r = setup.rear_ride_height_m;
    AeroState state = Evaluate(car, h_f, h_r, drag_scale, floor_scale);
    if (q == 0.0) return state;
    for (int it = 0; it < kMaxIterations; ++it) {
        const double force_front = q * state.ClaFront();
        const double force_rear = q * state.ClaRear();
        const double new_f = std::max(
            kMinRideHeightM,
            setup.front_ride_height_m - force_front / chassis.front_ride_stiffness_n_per_m);
        const double new_r = std::max(
            kMinRideHeightM,
            setup.rear_ride_height_m - force_rear / chassis.rear_ride_stiffness_n_per_m);
        const double step = std::max(std::fabs(new_f - h_f), std::fabs(new_r - h_r));
        h_f += kDamping * (new_f - h_f);
        h_r += kDamping * (new_r - h_r);
        state = Evaluate(car, h_f, h_r, drag_scale, floor_scale);
        if (step < kToleranceM) break;
    }
    return state;
}

AeroTable::AeroTable(const CarParams& car, double rho, double v_max_m_s, double drag_scale,
                     double floor_scale)
    : car_(&car), rho_(rho), step_m_s_(kTableStepMs), drag_scale_(drag_scale),
      floor_scale_(floor_scale) {
    const int count = static_cast<int>(std::ceil(v_max_m_s / kTableStepMs)) + 2;
    states_.reserve(count);
    for (int i = 0; i < count; ++i) {
        states_.push_back(SolveState(car, rho, i * kTableStepMs, drag_scale, floor_scale));
    }
}

AeroState AeroTable::At(double v_air) const {
    if (v_air >= VMaxMs()) return SolveState(*car_, rho_, v_air, drag_scale_, floor_scale_);
    const double position = std::max(v_air, 0.0) / step_m_s_;
    const int i = static_cast<int>(position);
    const double frac = position - i;
    const AeroState& a = states_[i];
    const AeroState& b = states_[i + 1];
    auto mix = [frac](double x, double y) { return x + frac * (y - x); };
    AeroState s;
    s.cla_front_wing = mix(a.cla_front_wing, b.cla_front_wing);
    s.cla_rear_wing = mix(a.cla_rear_wing, b.cla_rear_wing);
    s.cla_floor = mix(a.cla_floor, b.cla_floor);
    s.cla_floor_front = mix(a.cla_floor_front, b.cla_floor_front);
    s.cda = mix(a.cda, b.cda);
    s.h_front_m = mix(a.h_front_m, b.h_front_m);
    s.h_rear_m = mix(a.h_rear_m, b.h_rear_m);
    s.stall_margin_m = mix(a.stall_margin_m, b.stall_margin_m);
    return s;
}

double DragForce(const AeroTable& table, double v_air) { return Q(table, v_air) * table.At(v_air).cda; }

double Downforce(const AeroTable& table, double v_air) { return Q(table, v_air) * table.At(v_air).Cla(); }

void AxleDownforce(const AeroTable& table, double v_air, double* front, double* rear) {
    const AeroState s = table.At(v_air);
    const double q = Q(table, v_air);
    *front = q * s.ClaFront();
    *rear = q * s.ClaRear();
}

double FloorDownforce(const AeroTable& table, double v_air) {
    return Q(table, v_air) * table.At(v_air).cla_floor;
}

double StallMargin(const AeroTable& table, double v_air) { return table.At(v_air).stall_margin_m; }

}  // namespace apex::physics::aero
