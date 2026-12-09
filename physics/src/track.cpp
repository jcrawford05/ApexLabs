#include "apex/physics/track.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "apex/physics/numeric.h"
#include "apex/physics/units.h"

namespace apex::physics {
namespace {

struct Resampled {
    std::vector<double> xs, ys, zs;
    double total = 0.0;
};

// Resample a closed outline to even spacing along its length.
Resampled ResampleClosed(const Outline& points, const std::vector<double>* heights) {
    const size_t n = points.size();
    Outline closed = points;
    closed.push_back(points[0]);
    std::vector<double> cumulative{0.0};
    for (size_t i = 0; i + 1 < closed.size(); ++i) {
        cumulative.push_back(cumulative.back() + PyHypot(closed[i + 1].first - closed[i].first,
                                                        closed[i + 1].second - closed[i].second));
    }
    Resampled out;
    out.total = cumulative.back();
    const double h = out.total / static_cast<double>(n);
    std::vector<double> z_closed;
    if (heights) {
        z_closed = *heights;
        z_closed.push_back((*heights)[0]);
    }
    size_t j = 0;
    for (size_t i = 0; i < n; ++i) {
        const double s = h * static_cast<double>(i);
        while (cumulative[j + 1] < s) ++j;
        const double span = cumulative[j + 1] - cumulative[j];
        const double f = span > 0.0 ? (s - cumulative[j]) / span : 0.0;
        out.xs.push_back(closed[j].first + f * (closed[j + 1].first - closed[j].first));
        out.ys.push_back(closed[j].second + f * (closed[j + 1].second - closed[j].second));
        if (heights) out.zs.push_back(z_closed[j] + f * (z_closed[j + 1] - z_closed[j]));
    }
    return out;
}

// Gaussian smoothing of a periodic sequence; smoothing_m is the standard deviation.
std::vector<double> SmoothClosed(const std::vector<double>& values, double smoothing_m, double step_m) {
    const long long n = static_cast<long long>(values.size());
    const double sigma = smoothing_m / step_m;
    const long long half = static_cast<long long>(std::ceil(3.0 * sigma));
    std::vector<double> weights;
    for (long long k = -half; k <= half; ++k) {
        weights.push_back(std::exp(-0.5 * std::pow(static_cast<double>(k) / sigma, 2.0)));
    }
    const double norm = PySumOf(weights);
    std::vector<double> out;
    out.reserve(values.size());
    for (long long i = 0; i < n; ++i) {
        PySum s;
        for (long long k = -half; k <= half; ++k) {
            s.Add(weights[k + half] * values[PyIMod(i + k, n)]);
        }
        out.push_back(s.Result() / norm);
    }
    return out;
}

// Linear interpolation of evenly spaced node values at step midpoints, shifted by offset_m.
std::vector<double> PerStep(const std::vector<double>& values, int n_steps, double ds,
                            double lap_length_m, double offset_m = 0.0) {
    const long long n = static_cast<long long>(values.size());
    const double scale = static_cast<double>(n) / lap_length_m;
    std::vector<double> out;
    out.reserve(n_steps);
    for (int step = 0; step < n_steps; ++step) {
        const double position = ((step + 0.5) * ds + offset_m) * scale;
        const double i = std::floor(position);
        const double f = position - i;
        const long long ii = static_cast<long long>(i);
        const double a = values[PyIMod(ii, n)];
        const double b = values[PyIMod(ii + 1, n)];
        out.push_back(a + f * (b - a));
    }
    return out;
}

}  // namespace

double TrackGrid::NodeCurvature(int node) const {
    const long long n = NSteps();
    return std::max(step_curvature[PyIMod(node - 1, n)], step_curvature[PyIMod(node, n)]);
}

std::vector<double> OutlineHeading(const Outline& points, double* length_m, double smoothing_m) {
    const size_t n = points.size();
    Resampled r = ResampleClosed(points, nullptr);
    const double h = r.total / static_cast<double>(n);
    const std::vector<double> xs = SmoothClosed(r.xs, smoothing_m, h);
    const std::vector<double> ys = SmoothClosed(r.ys, smoothing_m, h);
    std::vector<double> heading;
    heading.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const size_t j = (i + 1) % n;
        heading.push_back(std::atan2(ys[j] - ys[i], xs[j] - xs[i]));
    }
    if (length_m) *length_m = r.total;
    return heading;
}

std::vector<double> OutlineCurvature(const Outline& points, double* length_m, double smoothing_m) {
    const size_t n = points.size();
    double total = 0.0;
    const std::vector<double> heading = OutlineHeading(points, &total, smoothing_m);
    const double h = total / static_cast<double>(n);
    std::vector<double> curvature;
    curvature.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const double prev = heading[i == 0 ? n - 1 : i - 1];
        curvature.push_back(
            (PyMod(heading[i] - prev + units::kPi, 2.0 * units::kPi) - units::kPi) / h);
    }
    if (length_m) *length_m = total;
    return curvature;
}

std::vector<double> OutlineGrade(const Outline& points, const std::vector<double>& heights_m,
                                 double smoothing_m) {
    const size_t n = points.size();
    Resampled r = ResampleClosed(points, &heights_m);
    const double h = r.total / static_cast<double>(n);
    const std::vector<double> zs = SmoothClosed(r.zs, smoothing_m, h);
    std::vector<double> grade;
    grade.reserve(n);
    for (size_t i = 0; i < n; ++i) grade.push_back((zs[(i + 1) % n] - zs[i]) / h);
    return grade;
}

TrackGrid Discretise(const TrackModel& track, double ds_m) {
    if (ds_m <= 0.0) throw std::invalid_argument("ds_m must be positive");
    const double length = track.LengthM();
    const int n_steps = static_cast<int>(std::max<long long>(1, PyRound(length / ds_m)));
    const double ds = length / n_steps;

    TrackGrid grid;
    grid.ds_m = ds;
    size_t index = 0;
    double segment_end = track.segments[0].length_m;
    for (int step = 0; step < n_steps; ++step) {
        const double midpoint = (step + 0.5) * ds;
        while (midpoint >= segment_end && index < track.segments.size() - 1) {
            ++index;
            segment_end += track.segments[index].length_m;
        }
        const TrackSegment& seg = track.segments[index];
        grid.step_curvature.push_back(seg.CurvaturePerM());
        grid.step_segment.push_back(static_cast<int>(index));
        grid.step_sector.push_back(seg.sector);
    }
    if (!track.geometry_m.empty()) {
        double outline_length = 0.0;
        const std::vector<double> node_curvature = OutlineCurvature(track.geometry_m, &outline_length);
        const std::vector<double> k = PerStep(node_curvature, n_steps, ds, length);
        for (int i = 0; i < n_steps; ++i) grid.step_curvature[i] = std::fabs(k[i]);
        if (!track.elevation_m.empty()) {
            const std::vector<double> node_grade = OutlineGrade(track.geometry_m, track.elevation_m);
            grid.step_grade = PerStep(node_grade, n_steps, ds, length);
        }
        // The outline headings belong to its steps (midpoints half a step after
        // its nodes); interpolate the direction as a unit vector.
        const std::vector<double> outline_steps = OutlineHeading(track.geometry_m, nullptr);
        const double half = 0.5 * length / static_cast<double>(outline_steps.size());
        std::vector<double> cos_a, sin_a;
        for (double a : outline_steps) {
            cos_a.push_back(std::cos(a));
            sin_a.push_back(std::sin(a));
        }
        const std::vector<double> cos_h = PerStep(cos_a, n_steps, ds, length, -half);
        const std::vector<double> sin_h = PerStep(sin_a, n_steps, ds, length, -half);
        for (int i = 0; i < n_steps; ++i) grid.step_heading_rad.push_back(std::atan2(sin_h[i], cos_h[i]));
    }
    return grid;
}

}  // namespace apex::physics
