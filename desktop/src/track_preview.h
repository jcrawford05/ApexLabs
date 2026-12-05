#pragma once

#include <string>

struct Track;
struct Weather;

// Draw into the current panel, using the caller's preferred wind speed units.
void DrawTrackPreview(const Track& track, const Weather& weather, const std::string& wind);
