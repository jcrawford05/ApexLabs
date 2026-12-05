#include "track_preview.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <vector>

#include "imgui.h"
#include "theme.h"
#include "track_setup.h"
#include "widgets.h"

namespace {

using namespace theme;

constexpr ImU32 WithAlpha(ImU32 color, unsigned alpha) {
    return (color & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
}

struct Point2 {
    double x;
    double y;
};

struct Bounds2 {
    Point2 low;
    Point2 high;

    void Include(Point2 point) {
        low.x = std::min(low.x, point.x);
        low.y = std::min(low.y, point.y);
        high.x = std::max(high.x, point.x);
        high.y = std::max(high.y, point.y);
    }

    double Width() const { return high.x - low.x; }
    double Height() const { return high.y - low.y; }
    Point2 Center() const { return {low.x + Width() / 2, low.y + Height() / 2}; }
};

struct CircuitBounds {
    Bounds2 xy;
    size_t lowest = 0;
    size_t highest = 0;
    bool has_elevation = true;
};

std::optional<CircuitBounds> MeasureCircuit(const std::vector<TrackPoint>& points) {
    if (points.size() < 3) {
        return std::nullopt;
    }
    const Point2 start{points.front().x, points.front().y};
    CircuitBounds bounds{{start, start}};
    Point2 direction{0, 0};
    bool spans_area = false;
    for (size_t i = 0; i < points.size(); ++i) {
        const TrackPoint& point = points[i];
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
            return std::nullopt;
        }
        bounds.xy.Include({point.x, point.y});
        const Point2 offset{point.x - start.x, point.y - start.y};
        if (direction.x == 0 && direction.y == 0) {
            direction = offset;
        }
        spans_area |= direction.x * offset.y != direction.y * offset.x;
        if (!std::isfinite(point.z)) {
            bounds.has_elevation = false;
        } else {
            if (point.z < points[bounds.lowest].z) bounds.lowest = i;
            if (point.z > points[bounds.highest].z) bounds.highest = i;
        }
    }
    if (!spans_area) {
        return std::nullopt;
    }
    return bounds;
}

constexpr double kRadiansPerDegree = 0.017453292519943295;
constexpr double kDefaultYaw = -40.0 * kRadiansPerDegree;
constexpr double kDefaultElevation = 28.0 * kRadiansPerDegree;
constexpr int kElevationExaggeration = 4;

class OrthographicProjection {
public:
    OrthographicProjection(Point2 center, double yaw, double elevation)
        : center_(center), cos_yaw_(std::cos(yaw)), sin_yaw_(std::sin(yaw)),
          sin_elevation_(std::sin(elevation)), cos_elevation_(std::cos(elevation)) {}

    Point2 Project(double x, double y, double relative_z) const {
        // Yaw rotates XY counterclockwise from above. Elevation is measured
        // above XY: 90 degrees is top-down. Screen Y increases downwards.
        x -= center_.x;
        y -= center_.y;
        const double right = cos_yaw_ * x - sin_yaw_ * y;
        const double forward = sin_yaw_ * x + cos_yaw_ * y;
        return {right, -forward * sin_elevation_ - relative_z * cos_elevation_};
    }

private:
    Point2 center_;
    double cos_yaw_;
    double sin_yaw_;
    double sin_elevation_;
    double cos_elevation_;
};

struct CanvasFit {
    Point2 scene_center;
    ImVec2 canvas_center;
    double pixels_per_metre;

    ImVec2 operator()(Point2 point) const {
        return ImVec2(
            canvas_center.x + static_cast<float>((point.x - scene_center.x) * pixels_per_metre),
            canvas_center.y + static_cast<float>((point.y - scene_center.y) * pixels_per_metre));
    }
};

CanvasFit FitScene(const Bounds2& circuit, const Bounds2& scene, ImVec2 origin, ImVec2 size) {
    const double padding = std::clamp(std::min(size.x, size.y) * 0.045F, 12.0F, 24.0F);
    const double available_width = size.x - 2 * padding;
    const double available_height = size.y - 2 * padding;
    const double scale = std::min({0.84 * size.x / circuit.Width(),
                                  available_width / scene.Width(),
                                  available_height / scene.Height()});
    const Point2 target = circuit.Center();
    const Point2 center = scene.Center();
    // Center on the circuit as far as the plane's fit allows on each axis.
    const double slack_x = std::max(0.0, (available_width / scale - scene.Width()) * 0.5);
    const double slack_y = std::max(0.0, (available_height / scale - scene.Height()) * 0.5);
    return {
        {center.x + std::clamp(target.x - center.x, -slack_x, slack_x),
         center.y + std::clamp(target.y - center.y, -slack_y, slack_y)},
        ImVec2(origin.x + size.x / 2, origin.y + size.y / 2),
        scale,
    };
}

bool SamePosition(ImVec2 a, ImVec2 b) {
    return a.x == b.x && a.y == b.y;
}

void AppendPoint(std::vector<ImVec2>& path, ImVec2 point) {
    if (path.empty() || !SamePosition(path.back(), point)) {
        path.push_back(point);
    }
}

void DrawDashedLoop(ImDrawList& draw, const std::vector<ImVec2>& path) {
    constexpr double kDash = 5.0;
    constexpr double kGap = 4.0;
    double remaining = kDash;
    bool drawing = true;
    for (size_t i = 0; i < path.size(); ++i) {
        const ImVec2 a = path[i];
        const ImVec2 b = path[(i + 1) % path.size()];
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        const double length = std::hypot(dx, dy);
        for (double travelled = 0; travelled < length;) {
            const double step = std::min(remaining, length - travelled);
            const double end = travelled + step;
            if (drawing) {
                const auto at = [&](double distance) {
                    const double t = distance / length;
                    return ImVec2(static_cast<float>(a.x + t * dx), static_cast<float>(a.y + t * dy));
                };
                draw.AddLine(at(travelled), at(end), WithAlpha(setup::kPillText, 120), 1.25F);
            }
            travelled = end;
            remaining -= step;
            if (remaining < 1e-6) {
                drawing = !drawing;
                remaining = drawing ? kDash : kGap;
            }
        }
    }
}

template <typename ProjectGround>
void DrawReferencePlane(ImDrawList& draw, const Bounds2& plane, ProjectGround ground) {
    const ImVec2 corners[] = {
        ground(plane.low.x, plane.low.y),
        ground(plane.low.x, plane.high.y),
        ground(plane.high.x, plane.high.y),
        ground(plane.high.x, plane.low.y),
    };
    draw.AddConvexPolyFilled(corners, 4, setup::kSummary);
    // Equal world spacing on both axes, with at most seven inner lines per axis.
    const double step = std::max(plane.Width(), plane.Height()) / 8.0;
    for (int i = 1; i < 8; ++i) {
        const double x = plane.low.x + i * step;
        const double y = plane.low.y + i * step;
        if (x < plane.high.x) {
            draw.AddLine(ground(x, plane.low.y), ground(x, plane.high.y), setup::kDivider);
        }
        if (y < plane.high.y) {
            draw.AddLine(ground(plane.low.x, y), ground(plane.high.x, y), setup::kDivider);
        }
    }
    draw.AddPolyline(corners, 4, setup::kTrack, ImDrawFlags_Closed, 1.0F);
}

double DistanceXY(const TrackPoint& a, const TrackPoint& b) {
    return std::hypot(static_cast<double>(b.x) - a.x, static_cast<double>(b.y) - a.y);
}

template <typename ProjectGround, typename ProjectElevated>
void DrawGuides(ImDrawList& draw, const std::vector<TrackPoint>& points,
                ProjectGround ground, ProjectElevated elevated) {
    double lap_length = DistanceXY(points.back(), points.front());
    for (size_t i = 1; i < points.size(); ++i) {
        lap_length += DistanceXY(points[i - 1], points[i]);
    }
    constexpr int kGuideCount = 40;
    const double spacing = lap_length / kGuideCount;
    double distance = 0.0;
    int next = 0;
    for (size_t i = 0; i < points.size() && next < kGuideCount; ++i) {
        const auto& point = points[i];
        if (i > 0) distance += DistanceXY(points[i - 1], point);
        if (distance < next * spacing) continue;
        const ImVec2 a = ground(point.x, point.y);
        const ImVec2 b = elevated(point);
        if (!SamePosition(a, b)) {
            draw.AddLine(a, b, WithAlpha(setup::kAccentValue, 105));
        }
        // If a sparse segment crosses several intervals, use just its endpoint.
        next = std::max(next + 1, static_cast<int>(distance / spacing) + 1);
    }
}

class SceneLabels {
public:
    SceneLabels(ImVec2 origin, ImVec2 size)
        : lo_(origin.x + 4, origin.y + 4), hi_(origin.x + size.x - 4, origin.y + size.y - 4) {}

    void Draw(ImDrawList& draw, ImVec2 anchor, const char* text, ImU32 color) {
        const ImVec2 text_size = ui::TextSize(Face::PlexSemiBold, 10.0F, text);
        const ImVec2 size(text_size.x + 8, text_size.y + 4);
        constexpr float kGap = 7.0F;
        const ImVec2 candidates[] = {
            {anchor.x + kGap, anchor.y - kGap - size.y},
            {anchor.x + kGap, anchor.y + kGap},
            {anchor.x - kGap - size.x, anchor.y - kGap - size.y},
            {anchor.x - kGap - size.x, anchor.y + kGap},
        };
        for (const ImVec2 pos : candidates) {
            const ImVec2 end(pos.x + size.x, pos.y + size.y);
            if (pos.x < lo_.x || pos.y < lo_.y || end.x > hi_.x || end.y > hi_.y) continue;
            const auto overlaps = [&](const Bounds2& b) {
                return pos.x < b.high.x && end.x > b.low.x && pos.y < b.high.y && end.y > b.low.y;
            };
            if (std::any_of(used_.begin(), used_.begin() + count_, overlaps)) continue;
            draw.AddRectFilled(pos, end, setup::kMap, 4.0F);
            ui::TextAt(&draw, ImVec2(pos.x + 4, pos.y + 2), Face::PlexSemiBold, 10.0F, color, text);
            used_[count_++] = {{pos.x, pos.y}, {end.x, end.y}};
            return;
        }
    }

private:
    ImVec2 lo_;
    ImVec2 hi_;
    std::array<Bounds2, 3> used_{};
    size_t count_ = 0;
};

void DrawStartFinish(ImDrawList& draw, ImVec2 start, ImVec2 next) {
    const float dx = next.x - start.x;
    const float dy = next.y - start.y;
    const float tick = 6.0F / std::hypot(dx, dy);
    const ImVec2 a(start.x - dy * tick, start.y + dx * tick);
    const ImVec2 b(start.x + dy * tick, start.y - dx * tick);
    draw.AddLine(a, b, setup::kMap, 4.0F);
    draw.AddLine(a, b, kWhite, 2.0F);
}

void DrawCircuit(ImDrawList& draw, const std::vector<TrackPoint>& points,
                 const CircuitBounds& bounds, ImVec2 origin, ImVec2 size) {
    const bool is_3d = bounds.has_elevation;
    const double base_z = is_3d ? points[bounds.lowest].z : 0.0;
    const Point2 center = bounds.xy.Center();
    const OrthographicProjection camera(center, is_3d ? kDefaultYaw : 0.0,
        is_3d ? kDefaultElevation : 90.0 * kRadiansPerDegree);
    const auto project_ground = [&](double x, double y) { return camera.Project(x, y, 0.0); };
    const auto project = [&](const TrackPoint& p) {
        const double relative_z = is_3d ? p.z - base_z : 0.0;
        return camera.Project(p.x, p.y, relative_z * kElevationExaggeration);
    };

    const Point2 first = project(points.front());
    Bounds2 circuit{first, first};
    for (const TrackPoint& point : points) {
        circuit.Include(project(point));
    }
    Bounds2 scene = circuit;
    // A square in world XY keeps the grid spacing and footprint consistent.
    const double half_side = 0.53 * std::max(bounds.xy.Width(), bounds.xy.Height());
    const Bounds2 plane{{center.x - half_side, center.y - half_side},
                        {center.x + half_side, center.y + half_side}};
    if (is_3d) {
        // The projected plane encloses the entire ground outline.
        for (double x : {plane.low.x, plane.high.x}) {
            for (double y : {plane.low.y, plane.high.y}) {
                scene.Include(project_ground(x, y));
            }
        }
    }
    const CanvasFit fit = FitScene(circuit, scene, origin, size);
    const auto ground = [&](double x, double y) { return fit(project_ground(x, y)); };
    const auto elevated = [&](const TrackPoint& p) { return fit(project(p)); };

    std::vector<ImVec2> path;
    path.reserve(points.size());
    if (is_3d) {
        DrawReferencePlane(draw, plane, ground);
        for (const TrackPoint& point : points) {
            AppendPoint(path, ground(point.x, point.y));
        }
        DrawDashedLoop(draw, path);
        DrawGuides(draw, points, ground, elevated);
        path.clear();
    }
    for (const TrackPoint& point : points) {
        AppendPoint(path, elevated(point));
    }
    if (SamePosition(path.front(), path.back())) {
        path.pop_back();
    }
    if (path.size() < 3) return;

    const int count = static_cast<int>(path.size());
    draw.AddPolyline(path.data(), count, WithAlpha(kRed, 42), ImDrawFlags_Closed, 7.0F);
    draw.AddPolyline(path.data(), count, kRed, ImDrawFlags_Closed, 3.0F);

    // Track::geometry starts at the lap line and implies a closed loop.
    SceneLabels labels(origin, size);
    DrawStartFinish(draw, path.front(), path[1]);
    labels.Draw(draw, path.front(), "S/F", setup::kValue);
    if (is_3d && points[bounds.highest].z - base_z >= 0.05) {
        const ImVec2 lo = elevated(points[bounds.lowest]);
        const ImVec2 hi = elevated(points[bounds.highest]);
        draw.AddCircleFilled(lo, 3.5F, setup::kMap);
        draw.AddCircle(lo, 3.5F, setup::kLabel);
        draw.AddCircleFilled(hi, 3.5F, setup::kAccentValue);
        char high[40];
        std::snprintf(high, sizeof(high), "High +%.1f m", points[bounds.highest].z - base_z);
        labels.Draw(draw, hi, high, setup::kAccentValue);
        labels.Draw(draw, lo, "Low 0 m", setup::kLabel);
    }
}

void DrawCanvas(const Track& track, const std::optional<CircuitBounds>& bounds, ImVec2 size) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, end, setup::kMap, 9.0F);
    draw.PushClipRect(origin, end, true);
    if (bounds && std::min(size.x, size.y) > 24.0F) {
        DrawCircuit(draw, track.geometry, *bounds, origin, size);
    } else if (!bounds) {
        const char* message = "Circuit geometry unavailable";
        const ImVec2 text = ui::TextSize(Face::PlexRegular, 12.0F, message);
        if (text.x <= size.x && text.y <= size.y) {
            ui::TextAt(&draw,
                       ImVec2(origin.x + (size.x - text.x) * 0.5F, origin.y + (size.y - text.y) * 0.5F),
                       Face::PlexRegular, 12.0F, setup::kPillText, message);
        }
    }
    draw.PopClipRect();
    draw.AddRect(origin, end, setup::kSummaryBorder, 9.0F);
    ImGui::Dummy(size);
}

void DrawConditions(const char* preset, const std::string& wind, float rain_pct, ImVec2 size) {
    char rain[24] = "None";
    if (rain_pct > 0.0F) {
        std::snprintf(rain, sizeof(rain), "%.0f%%", rain_pct);
    }
    const char* labels[] = {"WEATHER", "WIND", "RAIN"};
    const char* values[] = {preset, wind.c_str(), rain};
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, end, setup::kSummary, 9.0F);
    draw.AddRect(origin, end, setup::kSummaryBorder, 9.0F);
    const float column_width = size.x / 3.0F;
    for (int i = 0; i < 3; ++i) {
        const float x = origin.x + i * column_width;
        if (i > 0) {
            draw.AddLine(ImVec2(x, origin.y + 8.0F), ImVec2(x, end.y - 8.0F), setup::kDivider);
        }
        draw.PushClipRect(ImVec2(x, origin.y), ImVec2(x + column_width, end.y), true);
        ui::TextAt(&draw, ImVec2(x + 12.0F, origin.y + 8.0F),
                   Face::PlexSemiBold, 9.0F, setup::kPillText, labels[i]);
        ui::TextAt(&draw, ImVec2(x + 12.0F, origin.y + 24.0F),
                   Face::PlexSemiBold, 13.0F, setup::kValue, values[i]);
        draw.PopClipRect();
    }
    ImGui::Dummy(size);
}

}  // namespace

void DrawTrackPreview(const Track& track, const Weather& weather, const std::string& wind) {
    const char* preset = WeatherPresetName(weather.preset);
    const ImVec2 header = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    if (width <= 0.0F) {
        return;
    }

    ui::SectionLabel("CIRCUIT PREVIEW");
    const ImVec2 preset_size = ui::TextSize(Face::PlexSemiBold, 10.0F, preset);
    const ImVec2 label_size = ui::TextSize(Face::PlexSemiBold, 9.0F, "CIRCUIT PREVIEW");
    const float badge_width = preset_size.x + 20.0F;
    if (width >= label_size.x + badge_width + 12.0F) {
        const ImVec2 badge(header.x + width - badge_width, header.y);
        ImDrawList& draw = *ImGui::GetWindowDrawList();
        const ImVec2 end(badge.x + badge_width, badge.y + preset_size.y + 8.0F);
        draw.AddRectFilled(badge, end, setup::kPill, 7.0F);
        draw.AddRect(badge, end, setup::kPillBorder, 7.0F);
        ui::TextAt(&draw, ImVec2(badge.x + 10.0F, badge.y + 4.0F),
                   Face::PlexSemiBold, 10.0F, setup::kLabel, preset);
    }
    ui::TextWrapped(Face::SpaceBold, 24.0F, setup::kTitle, track.name.c_str());
    const auto bounds = MeasureCircuit(track.geometry);
    const char* view = bounds && !bounds->has_elevation
        ? "TOP-DOWN VIEW  /  ELEVATION UNAVAILABLE" : "3D ELEVATION VIEW";
    const ImVec2 view_position = ImGui::GetCursorScreenPos();
    ui::SectionLabel(view);
    if (bounds && bounds->has_elevation) {
        char caption[40];
        std::snprintf(caption, sizeof(caption), "ELEVATION EXAGGERATED %d\xC3\x97", kElevationExaggeration);
        const float caption_width = ui::TextSize(Face::PlexSemiBold, 9.0F, caption).x;
        const float view_width = ui::TextSize(Face::PlexSemiBold, 9.0F, view).x;
        if (caption_width + view_width + 12.0F <= width) {
            ui::TextAt(ImGui::GetWindowDrawList(),
                ImVec2(view_position.x + width - caption_width, view_position.y),
                Face::PlexSemiBold, 9.0F, setup::kMuted2, caption);
        } else {
            ui::TextWrapped(Face::PlexSemiBold, 9.0F, setup::kMuted2, caption);
        }
    }

    constexpr float kFooterHeight = 48.0F;
    const float available = ImGui::GetContentRegionAvail().y;
    const float canvas_height = available - kFooterHeight - ImGui::GetStyle().ItemSpacing.y;
    if (canvas_height > 0.0F) {
        DrawCanvas(track, bounds, ImVec2(width, canvas_height));
    }
    if (available >= kFooterHeight) {
        DrawConditions(preset, wind, weather.rain_pct, ImVec2(width, kFooterHeight));
    }
}
