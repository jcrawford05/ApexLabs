// JSON loading (port of apexphys/params.py): physics/data parameter files,
// car files and track files. Files use the units people edit (psi, mm, deg,
// rpm, %, C); everything is converted to SI here.
#pragma once

#include <map>
#include <stdexcept>
#include <string>

#include "apex/physics/types.h"

namespace apex::physics {

class ParamError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Everything in physics/data, keyed by component name.
struct PhysicsData {
    std::map<std::string, PowerUnit> power_units;
    std::map<std::string, TireCompound> tire_compounds;
    std::map<std::string, AeroPackage> aero_packages;
    std::map<std::string, Chassis> chassis;
    std::map<std::string, BrakeSet> brake_sets;
    std::map<std::string, RegulationEra> eras;
    std::string default_era;
    Calibration calibration;
};

// The Car Setup screen's values in the units it shows (desktop vehicle.h
// defaults). Unset fields keep these defaults, as in params.UI_DEFAULT_SETUP.
struct SetupValues {
    double front_wing_angle_deg = 8.0;
    double rear_wing_angle_deg = 12.0;
    double front_ride_height_mm = 31.0;
    double rear_ride_height_mm = 78.0;
    double tire_pressure_front_psi = 22.5;
    double tire_pressure_rear_psi = 21.8;
    std::string power_map = "Race";
    double final_drive = 3.2;
    double shift_rpm = 14500.0;
    double ballast_kg = 5.0;
    double ballast_front_pct = 50.0;
    double brake_bias_front_pct = 57.0;
    std::string brake_cooling = "Standard";
};

PhysicsData LoadPhysicsData(const std::string& data_dir);

// Converts setup values to SI and checks the power map and brake cooling names.
CarSetup MakeSetup(const SetupValues& values, const PowerUnit& power_unit,
                   const std::string& where = "setup");

// Builds a car from component names (looked up in data; ParamError if unknown).
CarParams MakeCar(const PhysicsData& data, const std::string& name, const SetupValues& setup,
                  const std::string& power_unit, const std::string& tire, const std::string& aero,
                  const std::string& chassis, const std::string& brakes, const std::string& era);

// A car file in the app's vehicle format (database/data/sample_vehicle.json).
CarParams LoadCar(const std::string& path, const PhysicsData& data);
// A track file in the app's format (database/data/sample_track.json, tracks/*.json).
TrackModel LoadTrack(const std::string& path);

Environment DefaultEnvironment(const PhysicsData& data);  // desktop UI defaults
SolverConfig DefaultSolverConfig();

}  // namespace apex::physics
