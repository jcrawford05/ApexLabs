#include "track_preview_weather.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>

#include "imgui.h"
#include "theme.h"
#include "track_setup.h"
#include "widgets.h"

namespace {

using namespace theme;

constexpr int kMaxDrops = 256;
constexpr double kRainLoopSeconds = 120.0;
constexpr double kTau = 6.283185307179586;

struct Drop {
    float x;
    float phase;
    float length;
    int laps;
};

constexpr auto MakeDrops() {
    // Stratify X at every intensity and scramble the other attributes to avoid bands.
    std::array<Drop, kMaxDrops> drops{};
    for (int i = 0; i < kMaxDrops; ++i) {
        std::uint32_t seed = static_cast<std::uint32_t>(i + 1);
        seed = (seed ^ (seed >> 16)) * 0x7FEB352DU;
        seed = (seed ^ (seed >> 15)) * 0x846CA68BU;
        seed ^= seed >> 16;
        drops[i] = {
            ((i * 137 + 29) % 257 + 0.5F) / 257.0F,
            (static_cast<float>(seed & 0xFFFFU) + 0.5F) / 65536.0F,
            7.0F + static_cast<float>((seed >> 16) % 9),
            30 + 6 * static_cast<int>((seed >> 24) % 6),
        };
    }
    return drops;
}

constexpr auto kDrops = MakeDrops();

float RainIntensity(const Weather& weather) {
    return std::isfinite(weather.rain_pct)
        ? std::clamp(weather.rain_pct * 0.01F, 0.0F, 1.0F) : 0.0F;
}

float WindSpeed(const Weather& weather) {
    return std::isfinite(weather.wind_kmh) ? std::max(0.0F, weather.wind_kmh) : 0.0F;
}

bool IsSunny(const Weather& weather, float rain) {
    return weather.preset == WeatherPreset::Dry && rain == 0.0F;
}

ImVec2 SkyIconCenter(ImVec2 origin, ImVec2 size) {
    return ImVec2(origin.x + size.x - 31.0F, origin.y + 30.0F);
}

void DrawSun(ImDrawList& draw, ImVec2 center) {
    constexpr ImU32 kGold = Hex(0xDDB575);
    draw.AddCircle(center, 9.0F, kGold, 24, 1.25F);
    for (int ray = 0; ray < 8; ++ray) {
        const double angle = ray * kTau / 8.0;
        const float x = static_cast<float>(std::cos(angle));
        const float y = static_cast<float>(std::sin(angle));
        draw.AddLine(ImVec2(center.x + x * 13.0F, center.y + y * 13.0F),
                     ImVec2(center.x + x * 17.5F, center.y + y * 17.5F), kGold, 1.15F);
    }
}

void DrawCloud(ImDrawList& draw, ImVec2 center) {
    const auto p = [&](float x, float y) { return ImVec2(center.x + x, center.y + y); };
    const auto silhouette = [&] {
        draw.PathLineTo(p(-11.0F, 9.0F));
        draw.PathBezierCubicCurveTo(p(-22, 9), p(-22, -5), p(-12, -6), 7);
        draw.PathBezierCubicCurveTo(p(-8, -18), p(6, -18), p(11, -7), 9);
        draw.PathBezierCubicCurveTo(p(22, -8), p(23, 9), p(12, 9), 8);
    };
    silhouette();
    draw.PathFillConcave(Hex(0x31404D));
    silhouette();
    draw.PathStroke(Hex(0x8A9DAE), ImDrawFlags_Closed, 1.15F);
}

void DrawRain(ImDrawList& draw, ImVec2 origin, ImVec2 size, float intensity, double time) {
    constexpr float kWrapMargin = 17.0F;
    constexpr float kSlope = 0.20F;
    const float density = kMaxDrops * intensity;
    // Stay inside the canvas's rounded corners at the outer edges.
    draw.PushClipRect(ImVec2(origin.x + 3, origin.y + 3),
                      ImVec2(origin.x + size.x - 3, origin.y + size.y - 3), true);
    const int count = static_cast<int>(std::ceil(density));
    for (int i = 0; i < count; ++i) {
        const Drop& drop = kDrops[i];
        const float phase = static_cast<float>(
            std::fmod(drop.phase + time * drop.laps / kRainLoopSeconds, 1.0));
        // Wrap beyond both edges so the whole streak exits before respawning.
        const float y = phase * (size.y + 2.0F * kWrapMargin) - kWrapMargin;
        const float x = drop.x * size.x + (y - size.y * 0.5F) * kSlope;
        const float weight = std::min(1.0F, density - i);
        const auto alpha = static_cast<std::uint8_t>(std::ceil((53.0F + 22.0F * intensity) * weight));
        draw.AddLine(ImVec2(origin.x + x - drop.length * kSlope, origin.y + y - drop.length),
                     ImVec2(origin.x + x, origin.y + y), Hex(0x819EB3, alpha), 1.0F);
    }
    draw.PopClipRect();
}

void DrawWind(ImDrawList& draw, ImVec2 origin, ImVec2 size, float speed, double phase) {
    char speed_text[32];
    std::snprintf(speed_text, sizeof(speed_text), "%.0f km/h", speed);
    ui::TextAt(&draw, ImVec2(origin.x + 13, origin.y + 12),
               Face::PlexSemiBold, 9.0F, setup::kPillText, "WIND");
    ui::TextAt(&draw, ImVec2(origin.x + 13, origin.y + 24),
               Face::PlexSemiBold, 12.0F, Hex(0xA9B8C6), speed_text);

    if (speed <= 0.0F || size.x < 168.0F) return;
    for (int i = 0; i < 3; ++i) {
        const float motion = static_cast<float>(std::sin(kTau * (phase + i / 3.0)));
        const float x = origin.x + 81.0F + motion * 4.0F;
        const float y = origin.y + 21.0F + i * 6.5F;
        const float length = i == 1 ? 24.0F : 17.0F;
        const auto alpha = static_cast<std::uint8_t>(103.0F + 22.0F * motion);
        // Back-and-forth curved strokes with no arrowheads or map bearing.
        draw.PathLineTo(ImVec2(x, y));
        draw.PathBezierCubicCurveTo(ImVec2(x + length * 0.3F, y - 4.0F),
                                    ImVec2(x + length * 0.7F, y + 4.0F),
                                    ImVec2(x + length, y), 8);
        draw.PathStroke(Hex(0x9DB2C3, alpha), 0, 1.15F);
    }
}

}  // namespace

void TrackPreviewWeather::Advance(const Weather& weather, float delta_seconds) {
    if (!std::isfinite(delta_seconds) || delta_seconds <= 0.0F) return;
    // Limit catch-up after a long stall, keeping normal motion time-based.
    const double dt = std::min(delta_seconds, 0.1F);
    rain_time_ = std::fmod(rain_time_ + dt, kRainLoopSeconds);
    wind_phase_ = std::fmod(wind_phase_ + dt * std::min(WindSpeed(weather), 40.0F) * 0.03, 1.0);
}

void TrackPreviewWeather::DrawBackground(ImDrawList& draw, ImVec2 origin, ImVec2 size,
                                         const Weather& weather) {
    const float rain = RainIntensity(weather);
    const bool sunny = IsSunny(weather, rain);
    const ImU32 background = sunny ? setup::kMap : IM_COL32(
        12 + static_cast<int>(rain * 4),
        16 + static_cast<int>(rain * 6),
        22 + static_cast<int>(rain * 8), 255);
    draw.AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), background, 9.0F);
    if (sunny && size.x >= 56.0F && size.y >= 54.0F) {
        const ImVec2 center = SkyIconCenter(origin, size);
        draw.AddCircleFilled(center, 21.0F, Hex(0xC99858, 8), 24);
        draw.AddCircleFilled(center, 14.0F, Hex(0xC99858, 11), 24);
    }
}

void TrackPreviewWeather::DrawOverlay(ImDrawList& draw, ImVec2 origin, ImVec2 size,
                                      const Weather& weather) const {
    if (std::min(size.x, size.y) <= 24.0F) return;
    const float rain = RainIntensity(weather);
    if (rain > 0.0F) DrawRain(draw, origin, size, rain, rain_time_);

    if (size.y < 54.0F) return;
    if (size.x >= 112.0F) DrawWind(draw, origin, size, WindSpeed(weather), wind_phase_);
    if (size.x >= 56.0F) {
        const ImVec2 center = SkyIconCenter(origin, size);
        if (IsSunny(weather, rain)) DrawSun(draw, center);
        else DrawCloud(draw, center);
    }
}
