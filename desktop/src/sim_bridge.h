// Bridge from the Setup screens' state to the physics engine (apex_physics in
// ../physics) and from its lap solution back to a RunResult.
//
// The physics-side replacement for MakeModelRun (sample_model.h). It reads
// every Car Setup, Weather, Surface and Simulation setting; the track
// conditions are a placeholder model (physics/HANDOFF.md). The caller still
// fills the deltas against its reference, as it does for the sample model.
#pragma once

#include <string>

#include "run_result.h"
#include "track_setup.h"
#include "vehicle.h"

// Engine version string stored with physics runs.
extern const char* const kPhysicsEngineVersion;

// Where the build copies physics/data (base_directory ends with a separator).
inline std::string PhysicsDataDir(const std::string& base_directory) {
    return base_directory + "assets/physics";
}

// physics_data_dir is the folder holding physics/data's JSON files (the app
// copies them to assets/physics). Returns false with a reason when the data
// cannot be loaded, a part is not in the physics data, or the track cannot be
// solved; the caller can then fall back to the sample model.
bool MakePhysicsRun(
    const Track& track,
    const Vehicle& vehicle,
    const Weather& weather,
    const SurfaceSettings& surface,
    const SimulationSettings& simulation,
    const std::string& physics_data_dir,
    RunResult* out,
    std::string* why_not);

// Lap time only (no effects), for quick what-if comparisons such as the
// Compare screen's setup swaps. Negative when the lap cannot be solved.
float PhysicsLapTime(
    const Track& track,
    const Vehicle& vehicle,
    const Weather& weather,
    const SurfaceSettings& surface,
    const SimulationSettings& simulation,
    const std::string& physics_data_dir);
