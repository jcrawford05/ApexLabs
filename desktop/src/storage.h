// Conversions between the desktop app's structs and the JSON shapes used by
// the apex_db storage layer (database/src/apex_db.h) and by exported files
// (database/data/sample_*.json).
#pragma once

#include <functional>
#include <string>

#include <nlohmann/json.hpp>

#include "run_result.h"
#include "track_setup.h"
#include "vehicle.h"

namespace storage {

using json = nlohmann::json;

// Runs produced without the physics engine carry this engine version, which is
// how saved runs remember they hold sample numbers.
inline constexpr const char* kSampleEngineVersion = "sample (physics not connected)";
bool IsSampleEngine(const std::string& engine_version);

// ---- Cars (sample_vehicle.json shape) ---------------------------------------
json VehicleToJson(const Vehicle& vehicle, const std::string& regulation);
// Missing keys keep the Vehicle defaults, so older or partial files load.
Vehicle VehicleFromJson(const json& car);

// ---- Tracks (sample_track.json shape) ---------------------------------------
json TrackToJson(const Track& track);
Track TrackFromJson(const json& course);
bool SameSegments(const Track& a, const Track& b);

// ---- Track Setup page conditions --------------------------------------------
json WeatherToJson(const Weather& weather);
Weather WeatherFromJson(const json& weather);
json SurfaceToJson(const SurfaceSettings& surface);
SurfaceSettings SurfaceFromJson(const json& surface);
json SimulationToJson(const SimulationSettings& sim);
SimulationSettings SimulationFromJson(const json& sim);

// Named track setup preset: course + weather + surface + simulation.
json TrackSetupToJson(
    const std::string& name,
    const Track& track,
    const Weather& weather,
    const SurfaceSettings& surface,
    const SimulationSettings& sim);

// ---- Runs (sample_run.json shape) -------------------------------------------
json RunToJson(const RunResult& run, bool include_telemetry);
RunResult RunFromJson(const json& run);

// History row for Import / Export and Compare, from a Database::LoadRun result.
RunSummary SummaryFromRunJson(const json& run);

// "Name" -> "Name", or "Name 2" / "Name 3" … when `taken` returns true.
std::string UniqueName(
    const std::string& desired,
    const std::function<bool(const std::string&)>& taken);

// ---- File helpers -----------------------------------------------------------
// "~/x" -> "$HOME/x". Other paths are returned unchanged.
std::string ExpandHome(const std::string& path);
// Creates the parent folder of `path` (and its parents). False on failure.
bool EnsureParentDir(const std::string& path, std::string* error);
bool EnsureDir(const std::string& dir, std::string* error);
bool WriteTextFile(const std::string& path, const std::string& text, std::string* error);
bool ReadTextFile(const std::string& path, std::string* text, std::string* error);

}  // namespace storage
