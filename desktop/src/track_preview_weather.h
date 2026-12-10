#pragma once

struct ImDrawList;
struct ImVec2;
struct Weather;

// Only animation phases persist. Every draw reads the live weather configuration.
class TrackPreviewWeather {
public:
    void Advance(const Weather& weather, float delta_seconds);
    void SetRainCanvasSize(ImVec2 size);
    static void DrawBackground(ImDrawList& draw, ImVec2 origin, ImVec2 size,
                               const Weather& weather);
    void DrawOverlay(ImDrawList& draw, ImVec2 origin, ImVec2 size,
                     const Weather& weather) const;

private:
    double rain_time_ = 0.0;
    double rain_drift_ = 0.0;
    double rain_motion_aspect_ = 1.6;
    double rain_canvas_aspect_ = rain_motion_aspect_;
    double wind_phase_ = 0.0;
};
