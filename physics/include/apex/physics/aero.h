// C2. Aerodynamic forces (port of apexphys/aero.py).
//
// Front wing, rear wing and floor (with ground effect, rake and stall), plus a
// drag-only body term. Downforce compresses the suspension, so each speed is
// a fixed point on the two ride heights; the solver reads a table of the
// coefficients over air speed, built once per car, air density and the
// track-condition drag and floor factors.
#pragma once

#include <vector>

#include "apex/physics/types.h"

namespace apex::physics::aero {

double WingLiftCoefficient(const Wing& wing, double alpha_rad, double height_m);
double WingDragCoefficient(const Wing& wing, double cl);
double FloorCurve(const Floor& floor, double height_m, double rake_rad);
double EraFloorScale(const CarParams& car);

// Coefficients (area times coefficient, m^2) and ride heights at one speed.
struct AeroState {
    double cla_front_wing = 0.0;
    double cla_rear_wing = 0.0;
    double cla_floor = 0.0;
    double cla_floor_front = 0.0;
    double cda = 0.0;
    double h_front_m = 0.0;
    double h_rear_m = 0.0;
    double stall_margin_m = 0.0;

    double ClaFront() const { return cla_front_wing + cla_floor_front; }
    double ClaRear() const { return cla_rear_wing + cla_floor - cla_floor_front; }
    double Cla() const { return cla_front_wing + cla_rear_wing + cla_floor; }
};

AeroState StaticState(const CarParams& car);
AeroState SolveState(const CarParams& car, double rho, double v_air,
                     double drag_scale = 1.0, double floor_scale = 1.0);

class AeroTable {
public:
    AeroTable(const CarParams& car, double rho, double v_max_m_s,
              double drag_scale = 1.0, double floor_scale = 1.0);

    double VMaxMs() const { return step_m_s_ * static_cast<double>(states_.size() - 1); }
    double Rho() const { return rho_; }
    AeroState At(double v_air) const;

private:
    const CarParams* car_;
    double rho_;
    double step_m_s_;
    double drag_scale_;
    double floor_scale_;
    std::vector<AeroState> states_;
};

double DragForce(const AeroTable& table, double v_air);
double Downforce(const AeroTable& table, double v_air);
void AxleDownforce(const AeroTable& table, double v_air, double* front, double* rear);
double FloorDownforce(const AeroTable& table, double v_air);
double StallMargin(const AeroTable& table, double v_air);

}  // namespace apex::physics::aero
