// Track discretisation (port of apexphys/track.py): the lap becomes equal
// steps with a curvature, slope, heading, segment and sector each.
#pragma once

#include <utility>
#include <vector>

#include "apex/physics/types.h"

namespace apex::physics {

struct TrackGrid {
    double ds_m = 0.0;
    std::vector<double> step_curvature;  // 1/m
    std::vector<int> step_segment;
    std::vector<int> step_sector;
    std::vector<double> step_grade;  // empty without heights
    std::vector<double> step_heading_rad;  // empty without an outline

    double Grade(int step) const { return step_grade.empty() ? 0.0 : step_grade[step]; }
    int NSteps() const { return static_cast<int>(step_curvature.size()); }
    double LengthM() const { return ds_m * NSteps(); }
    double NodeCurvature(int node) const;
};

using Outline = std::vector<std::pair<double, double>>;

// Heading of each step of a closed outline (radians from +x towards +y), and its length.
std::vector<double> OutlineHeading(const Outline& points, double* length_m,
                                   double smoothing_m = 15.0);
// Signed curvature at the outline's nodes (left positive), and its length.
std::vector<double> OutlineCurvature(const Outline& points, double* length_m,
                                     double smoothing_m = 15.0);
// Slope of each step of a closed outline (rise over run).
std::vector<double> OutlineGrade(const Outline& points, const std::vector<double>& heights_m,
                                 double smoothing_m = 40.0);

TrackGrid Discretise(const TrackModel& track, double ds_m);

}  // namespace apex::physics
