#include "track_preview.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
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
constexpr float kMinimumExaggeration = 1.0F;
constexpr float kMaximumExaggeration = 12.0F;
constexpr float kExaggerationStep = 0.5F;
constexpr float kMinimumPitch = 10.0F;
constexpr float kMaximumPitch = 85.0F;
constexpr float kMinimumZoom = 0.5F;
constexpr float kMaximumZoom = 3.0F;
constexpr float kOrbitSensitivity = 0.35F;
constexpr float kToolbarHeight = 28.0F;

void ResetCamera(TrackPreviewState& state) {
    state.yaw_deg = static_cast<float>(kDefaultYaw / kRadiansPerDegree);
    state.pitch_deg = static_cast<float>(kDefaultElevation / kRadiansPerDegree);
    state.zoom = 1.0F;
    state.pan_x = 0.0F;
    state.pan_y = 0.0F;
}

void ApplyZoom(TrackPreviewState& state, float steps) {
    // The same multiplicative step is used by the wheel and toolbar buttons.
    state.zoom = std::clamp(
        state.zoom * std::pow(1.12F, steps), kMinimumZoom, kMaximumZoom);
}

void HashBytes(std::uint64_t& hash, const void* data, size_t size) {
    constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= kFnvPrime;
    }
}

std::uint64_t GeometryRevision(const Track& track) {
    std::uint64_t hash = 1469598103934665603ULL;
    HashBytes(hash, track.name.data(), track.name.size());
    HashBytes(hash, &track.geometry_step_m, sizeof(track.geometry_step_m));
    const size_t count = track.geometry.size();
    HashBytes(hash, &count, sizeof(count));
    for (const TrackPoint& point : track.geometry) {
        HashBytes(hash, &point.x, sizeof(point.x));
        HashBytes(hash, &point.y, sizeof(point.y));
        HashBytes(hash, &point.z, sizeof(point.z));
    }
    return hash;
}

void SyncCameraToGeometry(const Track& track, TrackPreviewState& state) {
    const std::uint64_t revision = GeometryRevision(track);
    if (!state.has_geometry_revision) {
        state.geometry_revision = revision;
        state.has_geometry_revision = true;
        return;
    }
    if (state.geometry_revision != revision) {
        state.geometry_revision = revision;
        ResetCamera(state);
    }
}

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

struct CircuitAnnotations {
    ImVec2 start;
    ImVec2 next;
    ImVec2 low;
    ImVec2 high;
    double elevation_range = 0.0;
};

std::optional<CircuitAnnotations> DrawCircuit(
    ImDrawList& draw, const std::vector<TrackPoint>& points, const CircuitBounds& bounds,
    ImVec2 origin, ImVec2 size, const TrackPreviewState& state) {
    const bool is_3d = bounds.has_elevation;
    const double base_z = is_3d ? points[bounds.lowest].z : 0.0;
    const Point2 center = bounds.xy.Center();
    const OrthographicProjection camera(
        center,
        is_3d ? state.yaw_deg * kRadiansPerDegree : 0.0,
        is_3d ? state.pitch_deg * kRadiansPerDegree : 90.0 * kRadiansPerDegree);
    const auto project_ground = [&](double x, double y) { return camera.Project(x, y, 0.0); };
    const auto rendered_z = [&](const TrackPoint& point) {
        return is_3d ? (point.z - base_z) * state.elevation_exaggeration : 0.0;
    };

    // Fitting always uses the approved Phase 2 orientation. This preserves its
    // exact default composition and keeps the base magnification stable while
    // the user orbits. User zoom is applied separately below.
    const OrthographicProjection fit_camera(
        center, is_3d ? kDefaultYaw : 0.0,
        is_3d ? kDefaultElevation : 90.0 * kRadiansPerDegree);
    const auto fit_ground = [&](double x, double y) { return fit_camera.Project(x, y, 0.0); };
    const auto fit_elevated = [&](const TrackPoint& p) {
        return fit_camera.Project(p.x, p.y, rendered_z(p));
    };

    const Point2 first = fit_elevated(points.front());
    Bounds2 circuit{first, first};
    for (const TrackPoint& point : points) {
        circuit.Include(fit_elevated(point));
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
                scene.Include(fit_ground(x, y));
            }
        }
    }
    CanvasFit fit = FitScene(circuit, scene, origin, size);
    fit.pixels_per_metre *= is_3d ? state.zoom : 1.0F;
    if (is_3d) {
        fit.canvas_center.x += state.pan_x;
        fit.canvas_center.y += state.pan_y;
    }
    const auto ground = [&](double x, double y) { return fit(project_ground(x, y)); };
    const auto elevated = [&](const TrackPoint& p) {
        return fit(camera.Project(p.x, p.y, rendered_z(p)));
    };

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
    if (path.size() < 3) return std::nullopt;

    const int count = static_cast<int>(path.size());
    draw.AddPolyline(path.data(), count, WithAlpha(kRed, 42), ImDrawFlags_Closed, 7.0F);
    draw.AddPolyline(path.data(), count, kRed, ImDrawFlags_Closed, 3.0F);

    // Track::geometry starts at the lap line and implies a closed loop.
    CircuitAnnotations annotations{};
    annotations.start = path.front();
    annotations.next = path[1];
    if (is_3d && points[bounds.highest].z - base_z >= 0.05) {
        annotations.low = elevated(points[bounds.lowest]);
        annotations.high = elevated(points[bounds.highest]);
        annotations.elevation_range = points[bounds.highest].z - base_z;
    }
    return annotations;
}

void DrawAnnotations(ImDrawList& draw, ImVec2 origin, ImVec2 size,
                     const CircuitAnnotations& annotations) {
    SceneLabels labels(origin, size);
    DrawStartFinish(draw, annotations.start, annotations.next);
    labels.Draw(draw, annotations.start, "S/F", setup::kValue);
    if (annotations.elevation_range > 0.0) {
        draw.AddCircleFilled(annotations.low, 3.5F, setup::kMap);
        draw.AddCircle(annotations.low, 3.5F, setup::kLabel);
        draw.AddCircleFilled(annotations.high, 3.5F, setup::kAccentValue);
        char high[40];
        std::snprintf(high, sizeof(high), "High +%.1f m", annotations.elevation_range);
        labels.Draw(draw, annotations.high, high, setup::kAccentValue);
        labels.Draw(draw, annotations.low, "Low 0 m", setup::kLabel);
    }
}

void DrawCanvas(const char* id, const Track& track, const Weather& weather,
                const std::optional<CircuitBounds>& bounds, ImVec2 size,
                TrackPreviewState& state) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    TrackPreviewWeather::DrawBackground(draw, origin, size, weather);
    draw.PushClipRect(origin, end, true);
    std::optional<CircuitAnnotations> annotations;
    if (bounds && std::min(size.x, size.y) > 24.0F) {
        annotations = DrawCircuit(draw, track.geometry, *bounds, origin, size, state);
    }
    state.weather_animation.SetRainCanvasSize(size);
    state.weather_animation.DrawOverlay(draw, origin, size, weather);
    if (annotations) {
        DrawAnnotations(draw, origin, size, *annotations);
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

    ImGui::SetCursorScreenPos(origin);
    ImGui::InvisibleButton(
        id, size,
        ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool interactive = bounds && bounds->has_elevation &&
        std::min(size.x, size.y) > 24.0F;
    if (interactive && ImGui::IsItemActive()) {
        const ImVec2 delta = ImGui::GetIO().MouseDelta;
        const bool pan = ImGui::IsMouseDragging(ImGuiMouseButton_Right) ||
            (ImGui::GetIO().KeyShift && ImGui::IsMouseDragging(ImGuiMouseButton_Left));
        if (pan) {
            state.pan_x += delta.x;
            state.pan_y += delta.y;
        } else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            // In this projection the near edge moves right as yaw increases.
            state.yaw_deg += delta.x * kOrbitSensitivity;
            state.pitch_deg = std::clamp(
                state.pitch_deg + delta.y * kOrbitSensitivity,
                kMinimumPitch, kMaximumPitch);
        }
    }
    if (interactive && ImGui::IsItemHovered()) {
        const float wheel = ImGui::GetIO().MouseWheel;
        if (wheel != 0.0F) {
            ApplyZoom(state, wheel);
        }
    }
}

enum class CameraIcon { ZoomIn, ZoomOut, Reset, Expand };

bool CameraButton(const char* id, CameraIcon icon, const char* tooltip, bool enabled) {
    const ImVec2 kSize(28.0F, 28.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    if (!enabled) ImGui::BeginDisabled();
    ImGui::InvisibleButton(id, kSize);
    const bool clicked = enabled && ImGui::IsItemClicked();
    const bool hovered = enabled && ImGui::IsItemHovered();
    if (!enabled) ImGui::EndDisabled();

    ImDrawList& draw = *ImGui::GetWindowDrawList();
    if (hovered) {
        draw.AddRectFilled(position, ImVec2(position.x + kSize.x, position.y + kSize.y),
                           setup::kPill, 6.0F);
        draw.AddRect(position, ImVec2(position.x + kSize.x, position.y + kSize.y),
                     setup::kPillBorder, 6.0F);
    }
    const ImU32 color = enabled
        ? (hovered ? setup::kAccentValue : setup::kPillText)
        : WithAlpha(setup::kPillText, 70);
    const ImVec2 center(position.x + 14.0F, position.y + 14.0F);
    if (icon == CameraIcon::ZoomIn || icon == CameraIcon::ZoomOut) {
        const ImVec2 lens(center.x - 1.5F, center.y - 1.5F);
        draw.AddCircle(lens, 5.0F, color, 16, 1.5F);
        draw.AddLine(ImVec2(lens.x + 3.7F, lens.y + 3.7F),
                     ImVec2(lens.x + 7.0F, lens.y + 7.0F), color, 1.5F);
        draw.AddLine(ImVec2(lens.x - 2.5F, lens.y), ImVec2(lens.x + 2.5F, lens.y), color, 1.4F);
        if (icon == CameraIcon::ZoomIn) {
            draw.AddLine(ImVec2(lens.x, lens.y - 2.5F), ImVec2(lens.x, lens.y + 2.5F), color, 1.4F);
        }
    } else if (icon == CameraIcon::Reset) {
        draw.PathArcTo(center, 6.0F, -2.55F, 2.1F, 18);
        draw.PathStroke(color, 0, 1.5F);
        draw.AddTriangleFilled(
            ImVec2(center.x - 5.2F, center.y - 4.8F),
            ImVec2(center.x - 7.4F, center.y - 0.4F),
            ImVec2(center.x - 2.8F, center.y - 1.0F), color);
    } else {
        constexpr float kOuter = 6.0F;
        constexpr float kInner = 2.0F;
        draw.AddLine(ImVec2(center.x - kOuter, center.y - kInner),
                     ImVec2(center.x - kOuter, center.y - kOuter), color, 1.5F);
        draw.AddLine(ImVec2(center.x - kOuter, center.y - kOuter),
                     ImVec2(center.x - kInner, center.y - kOuter), color, 1.5F);
        draw.AddLine(ImVec2(center.x + kInner, center.y - kOuter),
                     ImVec2(center.x + kOuter, center.y - kOuter), color, 1.5F);
        draw.AddLine(ImVec2(center.x + kOuter, center.y - kOuter),
                     ImVec2(center.x + kOuter, center.y - kInner), color, 1.5F);
        draw.AddLine(ImVec2(center.x - kOuter, center.y + kInner),
                     ImVec2(center.x - kOuter, center.y + kOuter), color, 1.5F);
        draw.AddLine(ImVec2(center.x - kOuter, center.y + kOuter),
                     ImVec2(center.x - kInner, center.y + kOuter), color, 1.5F);
        draw.AddLine(ImVec2(center.x + kInner, center.y + kOuter),
                     ImVec2(center.x + kOuter, center.y + kOuter), color, 1.5F);
        draw.AddLine(ImVec2(center.x + kOuter, center.y + kOuter),
                     ImVec2(center.x + kOuter, center.y + kInner), color, 1.5F);
    }
    if (hovered) ImGui::SetTooltip("%s", tooltip);
    return clicked;
}

void DrawCameraToolbar(TrackPreviewState& state, bool allow_expand) {
    constexpr float kButtonWidth = 28.0F;
    constexpr float kGap = 5.0F;
    const int count = allow_expand ? 4 : 3;
    const float width = count * kButtonWidth + (count - 1) * kGap;
    const float available = ImGui::GetContentRegionAvail().x;
    const float start_x = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(start_x + std::max(0.0F, (available - width) * 0.5F));
    ImGui::PushID(allow_expand ? "normal_camera_toolbar" : "expanded_camera_toolbar");

    if (CameraButton("##zoom_in", CameraIcon::ZoomIn, "Zoom in", state.zoom < kMaximumZoom)) {
        ApplyZoom(state, 1.0F);
    }
    ImGui::SameLine(0.0F, kGap);
    if (CameraButton("##zoom_out", CameraIcon::ZoomOut, "Zoom out", state.zoom > kMinimumZoom)) {
        ApplyZoom(state, -1.0F);
    }
    ImGui::SameLine(0.0F, kGap);
    if (CameraButton("##reset", CameraIcon::Reset, "Reset camera", true)) {
        ResetCamera(state);
    }
    if (allow_expand) {
        ImGui::SameLine(0.0F, kGap);
        if (CameraButton("##expand", CameraIcon::Expand, "Expand preview", true)) {
            state.expanded = true;
        }
    }
    ImGui::PopID();
    ImGui::SetCursorPosX(start_x);
}

constexpr float kElevationSliderHeight = 16.0F;
constexpr float kElevationNoteSize = 9.0F;
constexpr char kElevationNote[] = "Visual adjustment only. Actual elevation remains unchanged.";

float PreviewControlsHeight() {
    // Each control row also has one item gap after it.
    return kToolbarHeight + kElevationSliderHeight +
        LineHeight(Face::PlexRegular, kElevationNoteSize) +
        3.0F * ImGui::GetStyle().ItemSpacing.y;
}

void DrawElevationControl(TrackPreviewState& state) {
    constexpr char kLabel[] = "Elevation exaggeration";
    constexpr char kMultiplierFormat[] = "%.1f\xC3\x97";
    constexpr float kGap = 8.0F;
    const float available = ImGui::GetContentRegionAvail().x;
    const float width = std::min(available, 410.0F);
    const float label_width = ui::TextSize(Face::PlexRegular, 10.0F, kLabel).x;
    const float value_width = ui::TextSize(Face::PlexSemiBold, 10.0F, "12.0\xC3\x97").x;
    const float slider_width = width - label_width - value_width - 2.0F * kGap;
    const float start_x = ImGui::GetCursorPosX();
    const float control_x = start_x + (available - width) * 0.5F;
    ImGui::SetCursorPosX(control_x);
    ui::Text(Face::PlexRegular, 10.0F, setup::kLabel, kLabel);
    ImGui::SameLine(0.0F, kGap);
    ui::TickSlider("##elevation_exaggeration", &state.elevation_exaggeration,
                   kMinimumExaggeration, kMaximumExaggeration, 12, slider_width,
                   kExaggerationStep);
    ImGui::SameLine(0.0F, kGap);
    char value[16];
    std::snprintf(value, sizeof(value), kMultiplierFormat, state.elevation_exaggeration);
    ui::Text(Face::PlexSemiBold, 10.0F, setup::kValue, value);
    ImGui::SetCursorPosX(control_x);
    ui::Text(Face::PlexRegular, kElevationNoteSize, setup::kPillText, kElevationNote);
    ImGui::SetCursorPosX(start_x);
}

std::string ElevationCaption(float exaggeration) {
    if (exaggeration == kMinimumExaggeration) {
        return "ACTUAL ELEVATION";
    }
    char caption[40];
    std::snprintf(caption, sizeof(caption), "ELEVATION EXAGGERATED %.1f\xC3\x97", exaggeration);
    return caption;
}

void DrawExpandedPreview(const Track& track, const Weather& weather,
                         const std::optional<CircuitBounds>& bounds,
                         TrackPreviewState& state) {
    constexpr const char* kPopup = "##expanded_track_preview";
    if (state.expanded && !ImGui::IsPopupOpen(kPopup)) {
        ImGui::OpenPopup(kPopup);
    }
    if (!state.expanded) return;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const ImVec2 size(
        std::max(320.0F, viewport->Size.x - 48.0F),
        std::max(260.0F, viewport->Size.y - 48.0F));
    ImGui::SetNextWindowPos(
        ImVec2(viewport->Pos.x + viewport->Size.x * 0.5F,
               viewport->Pos.y + viewport->Size.y * 0.5F),
        ImGuiCond_Always, ImVec2(0.5F, 0.5F));
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0F, 18.0F));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 14.0F);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, setup::kPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, setup::kPanelBorder);
    if (ImGui::BeginPopupModal(
            kPopup, nullptr,
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove |
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) {
        bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);
        const ImVec2 header = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        ui::TextAt(ImGui::GetWindowDrawList(), header, Face::PlexSemiBold, 9.0F,
                   setup::kPillText, "EXPANDED CIRCUIT PREVIEW");
        ui::TextAt(ImGui::GetWindowDrawList(), ImVec2(header.x, header.y + 15.0F),
                   Face::SpaceBold, 20.0F, setup::kTitle, track.name.c_str());
        const char* hint = "Left-drag to orbit  \xC2\xB7  Right-drag or Shift-drag to pan  \xC2\xB7  Scroll to zoom";
        ui::TextAt(ImGui::GetWindowDrawList(), ImVec2(header.x, header.y + 41.0F),
                   Face::PlexRegular, 10.0F, setup::kMuted2, hint);
        const bool interactive = bounds && bounds->has_elevation;
        if (interactive) {
            const std::string caption = ElevationCaption(state.elevation_exaggeration);
            const float caption_width = ui::TextSize(Face::PlexSemiBold, 9.0F, caption.c_str()).x;
            const float hint_width = ui::TextSize(Face::PlexRegular, 10.0F, hint).x;
            if (hint_width + caption_width + 12.0F <= width) {
                ui::TextAt(ImGui::GetWindowDrawList(),
                           ImVec2(header.x + width - caption_width, header.y + 41.0F),
                           Face::PlexSemiBold, 9.0F, setup::kMuted2, caption.c_str());
            }
        }

        ImGui::SetCursorScreenPos(ImVec2(header.x + width - 57.0F, header.y));
        if (ui::Pill("##close_expanded", "CLOSE", false)) close = true;
        ImGui::SetCursorScreenPos(ImVec2(header.x, header.y + 62.0F));

        const float canvas_height = ImGui::GetContentRegionAvail().y -
            (interactive ? PreviewControlsHeight() : 0.0F);
        if (canvas_height > 24.0F) {
            DrawCanvas("##expanded_track_canvas", track, weather, bounds,
                       ImVec2(width, canvas_height), state);
            if (interactive) {
                DrawCameraToolbar(state, false);
                DrawElevationControl(state);
            }
        }

        if (close) {
            state.expanded = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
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

void DrawTrackPreview(const Track& track, const Weather& weather,
                      const std::string& wind, TrackPreviewState& state) {
    SyncCameraToGeometry(track, state);
    // Both canvases read the same phases, even while the modal is open.
    state.weather_animation.Advance(weather, ImGui::GetIO().DeltaTime);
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
        const std::string caption = ElevationCaption(state.elevation_exaggeration);
        const float caption_width = ui::TextSize(Face::PlexSemiBold, 9.0F, caption.c_str()).x;
        const float view_width = ui::TextSize(Face::PlexSemiBold, 9.0F, view).x;
        if (caption_width + view_width + 12.0F <= width) {
            ui::TextAt(ImGui::GetWindowDrawList(),
                ImVec2(view_position.x + width - caption_width, view_position.y),
                Face::PlexSemiBold, 9.0F, setup::kMuted2, caption.c_str());
        } else {
            ui::TextWrapped(Face::PlexSemiBold, 9.0F, setup::kMuted2, caption.c_str());
        }
    }

    constexpr float kFooterHeight = 48.0F;
    const bool interactive = bounds && bounds->has_elevation;
    const float available = ImGui::GetContentRegionAvail().y;
    const float controls_height = interactive ? PreviewControlsHeight() : 0.0F;
    const float canvas_height = available - kFooterHeight -
        ImGui::GetStyle().ItemSpacing.y - controls_height;
    if (canvas_height > 0.0F) {
        DrawCanvas("##track_canvas", track, weather, bounds, ImVec2(width, canvas_height), state);
        if (interactive) {
            DrawCameraToolbar(state, true);
            DrawElevationControl(state);
        }
    }
    if (available >= kFooterHeight) {
        DrawConditions(preset, wind, weather.rain_pct, ImVec2(width, kFooterHeight));
    }
    DrawExpandedPreview(track, weather, bounds, state);
}
