// C5. Powertrain and drive force (port of apexphys/powertrain.py). Gears from 1.
#pragma once

#include "apex/physics/types.h"

namespace apex::physics::powertrain {

double EngineTorque(const PowerUnit& pu, double omega);
double MapScale(const CarParams& car);
double PeakPower(const CarParams& car);
int GearCount(const CarParams& car);
double TotalRatio(const CarParams& car, int gear);
double EngineSpeed(const CarParams& car, double v, int gear);
double GearSpeedLimit(const CarParams& car, int gear);
int SelectGear(const CarParams& car, double v);
double GearForce(const CarParams& car, double v, int gear);
double DriveForce(const CarParams& car, double v);
double ForceEnvelope(const CarParams& car, double v);
double EffectiveMass(const CarParams& car, double mass_kg, int gear);

}  // namespace apex::physics::powertrain
