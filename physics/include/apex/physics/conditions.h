// Track conditions (port of apexphys/conditions.py). PLACEHOLDER MODEL.
//
// Rain, track temperature, surface state and roughness, track evolution and
// tire wear give one grip factor on every tire's friction coefficient.
// Roughness also costs floor downforce, the brake ducts change the drag and
// the usable braking force, and wind adds a headwind along the track heading.
// The sizes are rough [CAL] estimates from physics/data, not physics; see the
// Python module for the formulas.
#pragma once

#include "apex/physics/types.h"

namespace apex::physics::conditions {

double WetGripFactor(const TireCompound& tire, const ConditionsCalibration& cal, double rain_frac);
double Wetness(const ConditionsCalibration& cal, double rain_frac);
double TrackTempFactor(const TireCompound& tire, const ConditionsCalibration& cal,
                       const Environment& env);
double SurfaceFactor(const ConditionsCalibration& cal, const Environment& env);
double EvolutionFactor(const ConditionsCalibration& cal, const Environment& env, int lap_index);
double WearFactor(const TireCompound& tire, int lap_index);
double GripFactor(const CarParams& car, const Environment& env, const ConditionsCalibration& cal,
                  int lap_index = 0);
double DragFactor(const CarParams& car, const ConditionsCalibration& cal);
double BrakeForceFactor(const CarParams& car, const ConditionsCalibration& cal);
double FloorFactor(const ConditionsCalibration& cal, const Environment& env);
// Wind against a car heading heading_rad (from +x east towards +y north).
double HeadwindMs(const Environment& env, const ConditionsCalibration& cal, double heading_rad);
double FuelAfterLaps(double start_fuel_kg, const ConditionsCalibration& cal, double lap_length_m,
                     int laps);
double TireTemperatureK(const TireCompound& tire, const Environment& env,
                        const ConditionsCalibration& cal, double a_x_m_s2, double a_y_m_s2);

// Index of name in kGripStates / kBrakeCooling; throws std::invalid_argument.
int GripStateIndex(const std::string& name);
int BrakeCoolingIndex(const std::string& name);

}  // namespace apex::physics::conditions
