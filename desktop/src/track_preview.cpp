#include "track_preview.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "imgui.h"
#include "theme.h"
#include "track_setup.h"
#include "widgets.h"

namespace {

using namespace theme;

constexpr ImU32 kCircuitGlow = (kRed & ~IM_COL32_A_MASK) | (44U << IM_COL32_A_SHIFT);

bool SamePosition(ImVec2 a, ImVec2 b) {
    return a.x == b.x && a.y == b.y;
}

bool DrawCircuit(ImDrawList& draw, const Track& track, ImVec2 origin, ImVec2 size) {
    const float padding = std::clamp(std::min(size.x, size.y) * 0.1F, 12.0F, 56.0F);
    if (track.geometry.size() < 3) {
        return false;
    }

    TrackPoint lo = track.geometry.front();
    TrackPoint hi = lo;
    for (const TrackPoint& point : track.geometry) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
            return false;
        }
        lo.x = std::min(lo.x, point.x);
        lo.y = std::min(lo.y, point.y);
        hi.x = std::max(hi.x, point.x);
        hi.y = std::max(hi.y, point.y);
    }
    const double width = static_cast<double>(hi.x) - lo.x;
    const double height = static_cast<double>(hi.y) - lo.y;
    if (width <= 0.0 || height <= 0.0) {
        return false;
    }

    const double scale = std::min((size.x - 2 * padding) / width, (size.y - 2 * padding) / height);
    const double center_x = lo.x + width * 0.5;
    const double center_y = lo.y + height * 0.5;
    const ImVec2 canvas_center(origin.x + size.x * 0.5F, origin.y + size.y * 0.5F);
    std::vector<ImVec2> outline;
    outline.reserve(track.geometry.size());
    for (const TrackPoint& point : track.geometry) {
        const ImVec2 pixel(
            canvas_center.x + static_cast<float>((point.x - center_x) * scale),
            canvas_center.y - static_cast<float>((point.y - center_y) * scale));
        if (outline.empty() || !SamePosition(outline.back(), pixel)) {
            outline.push_back(pixel);
        }
    }
    if (SamePosition(outline.front(), outline.back())) {
        outline.pop_back();
    }
    if (outline.size() < 3) {
        return false;
    }

    // Track::geometry is ordered from the lap start, with closure implied.
    const ImVec2 start = outline.front();
    const ImVec2 next = outline[1];
    const float dx = next.x - start.x;
    const float dy = next.y - start.y;
    if (std::none_of(outline.begin() + 2, outline.end(), [&](ImVec2 point) {
            return dx * (point.y - start.y) != dy * (point.x - start.x);
        })) {
        return false;
    }
    const int count = static_cast<int>(outline.size());
    draw.AddPolyline(outline.data(), count, kCircuitGlow, ImDrawFlags_Closed, 9.0F);
    draw.AddPolyline(outline.data(), count, kRed, ImDrawFlags_Closed, 3.5F);

    const float tick = 6.0F / std::hypot(dx, dy);
    const ImVec2 a(start.x - dy * tick, start.y + dx * tick);
    const ImVec2 b(start.x + dy * tick, start.y - dx * tick);
    draw.AddLine(a, b, setup::kMap, 4.0F);
    draw.AddLine(a, b, kWhite, 2.0F);
    const ImVec2 label(std::max(a.x, b.x) + 4.0F, std::min(a.y, b.y) - 4.0F);
    ui::TextAt(&draw, label, Face::PlexSemiBold, 9.0F, setup::kValue, "S/F");
    return true;
}

void DrawCanvas(const Track& track, ImVec2 size) {
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 end(origin.x + size.x, origin.y + size.y);
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, end, setup::kMap, 9.0F);
    draw.PushClipRect(origin, end, true);
    for (float x = 40.0F; x < size.x; x += 40.0F) {
        draw.AddLine(ImVec2(origin.x + x, origin.y), ImVec2(origin.x + x, end.y), setup::kMapGrid);
    }
    for (float y = 40.0F; y < size.y; y += 40.0F) {
        draw.AddLine(ImVec2(origin.x, origin.y + y), ImVec2(end.x, origin.y + y), setup::kMapGrid);
    }
    if (std::min(size.x, size.y) > 24.0F && !DrawCircuit(draw, track, origin, size)) {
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
    ui::SectionLabel("TOP-DOWN VIEW");

    constexpr float kFooterHeight = 48.0F;
    const float available = ImGui::GetContentRegionAvail().y;
    const float canvas_height = available - kFooterHeight - ImGui::GetStyle().ItemSpacing.y;
    if (canvas_height > 0.0F) {
        DrawCanvas(track, ImVec2(width, canvas_height));
    }
    if (available >= kFooterHeight) {
        DrawConditions(preset, wind, weather.rain_pct, ImVec2(width, kFooterHeight));
    }
}
