// Drawing geometry for a track map, built from the track's data.
//
// Tracks generated from OpenF1 store their centre line (Track::geometry); the
// map follows it. Tracks without one (made by hand) get a shape walked out
// from segment lengths and corner radii, closed up at the end.
#pragma once

#include <string>
#include <vector>

#include "imgui.h"
#include "track_setup.h"

struct TrackGeometry {
    ImVec2 design_size;                         // 840 x 504 design space
    std::vector<std::vector<ImVec2>> sections;  // one polyline per segment, in lap order
    std::vector<ImVec2> markers;                // numbered marker centre per segment
    std::vector<bool> marker_visible;           // false where it would overlap another
    ImVec2 start_finish[2];                     // S/F tick
    struct Label { ImVec2 pos; std::string text; };
    std::vector<Label> labels;                  // "S/F", "S1 | S2", "S2 | S3"
    struct Tick { ImVec2 a, b; };
    std::vector<Tick> sector_ticks;             // where sectors change
};

// Built once per track (cached by name and shape).
const TrackGeometry& GeometryFor(const Track& track);

// Maps design coordinates into a screen rectangle, keeping the aspect ratio.
struct MapTransform {
    ImVec2 offset;
    float scale = 1;
    ImVec2 operator()(ImVec2 p) const { return ImVec2(offset.x + p.x * scale, offset.y + p.y * scale); }
};
MapTransform FitTrack(const TrackGeometry& g, ImVec2 rect_min, ImVec2 rect_size, float margin);

// Returns the section under the mouse, or -1.
int HitTestSection(const TrackGeometry& g, const MapTransform& t, ImVec2 mouse, float max_dist);
