#pragma once

#include <cstdint>
#include <string>

#include "track_preview_weather.h"

struct Track;
struct Weather;

// Application-owned visualization and animation state shared by the normal and expanded
// circuit previews. Fitted scale is deliberately not stored here: it is
// derived from the current canvas size and multiplied by zoom.
struct TrackPreviewState {
    float yaw_deg = -40.0F;
    float pitch_deg = 28.0F;
    float zoom = 1.0F;
    float pan_x = 0.0F;
    float pan_y = 0.0F;
    float elevation_exaggeration = 4.0F;
    bool expanded = false;
    std::uint64_t geometry_revision = 0;
    bool has_geometry_revision = false;
    TrackPreviewWeather weather_animation;
};

// The footer uses the caller's preferred wind speed units.
void DrawTrackPreview(
    const Track& track,
    const Weather& weather,
    const std::string& wind,
    TrackPreviewState& state);
