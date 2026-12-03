// Track-side setup state for Car & Track Setup panels.
// Tracks come from the database; the built-in ones are generated from real
// OpenF1 laps (database/tools/generate_openf1_tracks.py).
#pragma once

#include <string>
#include <vector>

enum class SegmentType { Straight, Braking, Corner };

struct Segment {
    int seq = 0;
    std::string name;
    SegmentType type = SegmentType::Straight;
    int sector = 1;
    float length_m = 0.0F;
    float radius_m = 0.0F;
    std::string direction;  // corners: "left" / "right" (empty if unknown)
    bool has_elevation = false;
    float elevation_start_m = 0.0F;  // metres above the track's lowest point
    float elevation_end_m = 0.0F;
};

// Centre-line point in metres (+y north, z = height).
struct TrackPoint {
    float x = 0.0F;
    float y = 0.0F;
    float z = 0.0F;
};

// A real lap the track was built from (OpenF1), used as the baseline for
// sample runs until the physics engine is connected.
struct ReferenceLap {
    struct Sample {
        float distance_m = 0.0F;
        float speed_kmh = 0.0F;
        float throttle_pct = 0.0F;
        bool brake = false;
        int gear = 0;
    };
    std::string source;
    int driver_number = 0;
    float lap_time_s = 0.0F;
    float sector_times_s[3] = {};
    std::vector<float> section_times_s;  // one per segment
    std::vector<Sample> telemetry;       // ordered by distance

    bool Valid(size_t segment_count) const {
        return lap_time_s > 0.0F && telemetry.size() > 1 &&
            section_times_s.size() == segment_count;
    }
};

struct Track {
    std::string name;
    std::string country;
    std::string source;  // built-in, openf1, user
    int openf1_circuit_key = -1;
    std::vector<Segment> segments;
    float geometry_step_m = 0.0F;
    std::vector<TrackPoint> geometry;  // closed loop, evenly spaced
    ReferenceLap reference;

    float LengthM() const;
    float ElevationRangeM() const;
    int Corners() const;
    float LongestStraightM() const;
    const char* Character() const;
    float SegmentStartM(int index) const;
};

enum class WeatherPreset { Dry, Overcast, LightRain, Wet };

struct Weather {
    WeatherPreset preset = WeatherPreset::Dry;
    float air_c = 24.0F;
    float track_c = 38.0F;
    float humidity_pct = 42.0F;
    float wind_kmh = 12.0F;
    float rain_pct = 0.0F;
};

struct SurfaceSettings {
    int grip_state = 1;  // 0 = Green, 1 = Rubbered-in, 2 = Dusty
    float roughness_pct = 30.0F;
    bool track_evolution = true;
};

struct SimulationSettings {
    int laps = 1;
    int start = 0;  // 0 = Flying lap, 1 = Standing start
    float fuel_kg = 30.0F;
};

const char* WeatherPresetName(WeatherPreset preset);
const char* SegmentTypeName(SegmentType type);

// Lap time used by estimates when the track has no reference lap.
inline constexpr float kFallbackLapTimeS = 80.0F;
