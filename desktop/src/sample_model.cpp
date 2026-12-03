#include "sample_model.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr float kGrip[] = {1.80F, 1.65F, 1.52F};  // tire_catalog.json peak_grip_coeff
constexpr float kOptimalTempC[] = {95.0F, 100.0F, 108.0F};
// The Apex default car is a little slower than the real pole car.
constexpr float kOffset = 1.012F;
constexpr float kSpacingM = 5.0F;

// What the model reads from a car. Any one of these can be put back to the
// baseline car's value to see how much that setting moved a section.
struct CarFactors {
    float wing_total_deg = 24.0F;  // front + rear
    float drag_area_m2 = 1.10F;
    float grip = 1.65F;
    float power_kw = 745.0F;       // with the power map applied
    float brake_g = 5.0F;
    float mass_kg = 0.0F;
};

float BaselineMassKg() {
    const Vehicle v;
    return v.TotalMassKg() - v.ballast_kg;
}

CarFactors Baseline() {
    CarFactors c;
    c.mass_kg = BaselineMassKg();
    return c;
}

float PowerMapScale(const std::string& map) {
    if (map == "Qualifying") return 1.025F;
    if (map == "Save") return 0.96F;
    return 1.0F;
}

CarFactors FromVehicle(const Vehicle& v) {
    const int c = std::clamp(v.compound, 0, 2);
    CarFactors f;
    f.wing_total_deg = v.front_wing_deg + v.rear_wing_deg;
    f.drag_area_m2 = v.drag_area_m2;
    f.grip = kGrip[c];
    f.power_kw = v.engine_peak_kw * PowerMapScale(v.power_map);
    f.brake_g = v.brakes_max_decel_g;
    f.mass_kg = v.TotalMassKg();
    return f;
}

struct SegmentInfo {
    SegmentType type = SegmentType::Straight;
    float vmin_ref = 0.0F;  // km/h on the reference lap
    float vavg_ref = 0.0F;
};

// Time multiplier for one segment against the reference lap.
float Factor(const CarFactors& c, const SegmentInfo& s, float rain_pct) {
    const CarFactors b = Baseline();
    const float wing = c.wing_total_deg - b.wing_total_deg;
    const float package = c.drag_area_m2 / b.drag_area_m2;
    const float downforce = (1.0F + 0.035F * wing) * (1.0F + 1.2F * (package - 1.0F));
    // A high-downforce package costs roughly 3-4% of top speed, not its full
    // drag-area ratio.
    const float drag = (1.0F + 0.5F * (package - 1.0F)) * (1.0F + 0.012F * wing);
    // Downforce helps most in fast corners, but still counts in slow ones.
    const float aero_weight = std::clamp(std::pow(s.vmin_ref / 200.0F, 2.0F), 0.3F, 1.0F);
    const float wet = 1.0F - 0.0035F * rain_pct;
    // Compound grip coefficients differ by ~10%, but a real soft-vs-medium
    // gap is well under 1% of a lap, so only part of it reaches lap time.
    const float tire = 1.0F + 0.25F * (c.grip / b.grip - 1.0F);
    const float grip = tire * (1.0F + aero_weight * 0.45F * (downforce - 1.0F)) * wet;
    const float mass = c.mass_kg / b.mass_kg;
    float k = 1.0F;
    switch (s.type) {
        case SegmentType::Corner:
            k = 1.0F / std::sqrt(std::max(grip, 0.2F)) * (1.0F + 0.15F * (mass - 1.0F));
            break;
        case SegmentType::Braking: {
            const float stop = (c.brake_g / b.brake_g) * std::sqrt(std::max(grip, 0.2F));
            k = 1.0F / (1.0F + 0.3F * (stop - 1.0F)) * (1.0F + 0.3F * (mass - 1.0F));
            break;
        }
        case SegmentType::Straight: {
            const float fast = std::clamp(std::pow(s.vavg_ref / 300.0F, 2.0F), 0.2F, 1.0F);
            const float power = c.power_kw / b.power_kw;
            const float top = std::cbrt(power / drag);
            const float pull = power / mass;
            k = 1.0F / (1.0F + fast * (top - 1.0F)) /
                (1.0F + 0.3F * (1.0F - fast) * (pull - 1.0F)) *
                (1.0F + 0.0006F * rain_pct);
            break;
        }
    }
    return k * kOffset;
}

float RefSpeedAt(const ReferenceLap& ref, float d) {
    const auto& t = ref.telemetry;
    if (d <= t.front().distance_m) return t.front().speed_kmh;
    if (d >= t.back().distance_m) return t.back().speed_kmh;
    auto it = std::upper_bound(
        t.begin(), t.end(), d,
        [](float x, const ReferenceLap::Sample& s) { return x < s.distance_m; });
    const auto& b = *it;
    const auto& a = *(it - 1);
    const float span = b.distance_m - a.distance_m;
    const float f = span > 0.0F ? (d - a.distance_m) / span : 0.0F;
    return a.speed_kmh + (b.speed_kmh - a.speed_kmh) * f;
}

const ReferenceLap::Sample& RefSampleAt(const ReferenceLap& ref, float d) {
    const auto& t = ref.telemetry;
    auto it = std::lower_bound(
        t.begin(), t.end(), d,
        [](const ReferenceLap::Sample& s, float x) { return s.distance_m < x; });
    return it == t.end() ? t.back() : *it;
}

// ---- Setup effects -----------------------------------------------------------

enum class Setting { Wings, Package, Tires, Power, Brakes, Mass };

void ResetSetting(CarFactors& c, Setting s) {
    const CarFactors b = Baseline();
    switch (s) {
        case Setting::Wings: c.wing_total_deg = b.wing_total_deg; break;
        case Setting::Package: c.drag_area_m2 = b.drag_area_m2; break;
        case Setting::Tires: c.grip = b.grip; break;
        case Setting::Power: c.power_kw = b.power_kw; break;
        case Setting::Brakes: c.brake_g = b.brake_g; break;
        case Setting::Mass: c.mass_kg = b.mass_kg; break;
    }
}

std::string SettingName(Setting s) {
    switch (s) {
        case Setting::Wings: return "Wing angles";
        case Setting::Package: return "Aero package";
        case Setting::Tires: return "Tires";
        case Setting::Power: return "Power map";
        case Setting::Brakes: return "Brakes";
        case Setting::Mass: return "Car mass";
    }
    return "";
}

std::string SettingValue(Setting s, const Vehicle& v) {
    char buffer[96];
    switch (s) {
        case Setting::Wings:
            std::snprintf(buffer, sizeof(buffer), "F %.1f\xC2\xB0 / R %.1f\xC2\xB0",
                          v.front_wing_deg, v.rear_wing_deg);
            return buffer;
        case Setting::Package:
            return v.aero_name;
        case Setting::Tires:
            return v.SelectedTire().name;
        case Setting::Power:
            std::snprintf(buffer, sizeof(buffer), "%s, %.0f kW", v.power_map.c_str(), v.engine_peak_kw);
            return buffer;
        case Setting::Brakes:
            std::snprintf(buffer, sizeof(buffer), "%s, %.1f g max", v.brakes_name.c_str(),
                          v.brakes_max_decel_g);
            return buffer;
        case Setting::Mass:
            std::snprintf(buffer, sizeof(buffer), "%.0f kg (%.0f kg ballast)", v.TotalMassKg(),
                          v.ballast_kg);
            return buffer;
    }
    return "";
}

std::string Describe(Setting s, SegmentType type, bool gained) {
    const bool corner = type == SegmentType::Corner;
    const bool braking = type == SegmentType::Braking;
    switch (s) {
        case Setting::Wings:
        case Setting::Package:
            if (corner) {
                return gained ? "More downforce lets the car carry more speed through the corner."
                              : "Less downforce means less grip, so the car is slower through the corner.";
            }
            if (braking) {
                return gained ? "Extra downforce adds grip, so the car can brake later."
                              : "Less downforce means less grip, so the car has to brake earlier.";
            }
            return gained ? "Less drag lets the car reach a higher speed on the straight."
                          : "Extra drag costs straight-line speed.";
        case Setting::Tires:
            return gained ? "Softer tyres give more grip here." : "Harder tyres give up grip here.";
        case Setting::Power:
            return gained ? "More power pulls the car harder out of slow corners and down the straight."
                          : "Less power costs acceleration and top speed.";
        case Setting::Brakes:
            return gained ? "Stronger brakes let the car brake later." : "Weaker brakes mean braking earlier.";
        case Setting::Mass:
            return gained ? "A lighter car accelerates, brakes and turns a little better."
                          : "Extra mass slows the car in every phase of the lap.";
    }
    return "";
}

}  // namespace

bool MakeModelRun(
    const Track& track,
    const Vehicle& vehicle,
    const Weather& weather,
    RunResult* out,
    std::string* why_not) {
    const ReferenceLap& ref = track.reference;
    if (!ref.Valid(track.segments.size())) {
        if (why_not) {
            *why_not = track.name +
                " has no reference lap to base a sample run on. Runs on it need the physics engine.";
        }
        return false;
    }

    const CarFactors car = FromVehicle(vehicle);
    const CarFactors base = Baseline();
    const float rain = weather.rain_pct;
    const int count = static_cast<int>(track.segments.size());
    const float lap_m = track.LengthM();

    // Reference speeds per segment, and each segment's time multiplier.
    std::vector<SegmentInfo> info(static_cast<size_t>(count));
    std::vector<float> factor(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        const Segment& seg = track.segments[static_cast<size_t>(i)];
        const float a = track.SegmentStartM(i);
        const float b = a + seg.length_m;
        SegmentInfo& s = info[static_cast<size_t>(i)];
        s.type = seg.type;
        float lo = 1e9F, sum = 0.0F;
        int n = 0;
        for (float d = a; d <= b; d += kSpacingM) {
            const float v = RefSpeedAt(ref, d);
            lo = std::min(lo, v);
            sum += v;
            ++n;
        }
        s.vmin_ref = lo;
        s.vavg_ref = n ? sum / n : lo;
        factor[static_cast<size_t>(i)] = Factor(car, s, rain);
    }

    RunResult run;
    run.sample_data = true;
    run.vehicle_name = vehicle.name;
    run.track_name = track.name;
    run.weather_preset = WeatherPresetName(weather.preset);
    run.air_c = weather.air_c;
    run.track_c = weather.track_c;

    // Telemetry every 5 m: the reference trace sped up or slowed down by the
    // segment's multiplier.
    Telemetry& tel = run.telemetry;
    tel.spacing_m = kSpacingM;
    const int c = std::clamp(vehicle.compound, 0, 2);
    int seg_index = 0;
    for (float d = 0.0F; d < lap_m; d += kSpacingM) {
        while (seg_index + 1 < count && d >= track.SegmentStartM(seg_index + 1)) ++seg_index;
        const ReferenceLap::Sample& sample = RefSampleAt(ref, d);
        const float v = std::min(RefSpeedAt(ref, d) / factor[static_cast<size_t>(seg_index)], 360.0F);
        tel.speed_kmh.push_back(v);
        tel.throttle_pct.push_back(sample.throttle_pct);
        tel.brake_pct.push_back(sample.brake ? 100.0F : 0.0F);
        tel.tire_temp_c.push_back(kOptimalTempC[c] + (sample.brake ? 6.0F : 2.0F) + rain * -0.15F);
    }
    tel.reference_speed_kmh = tel.speed_kmh;

    float top = 0.0F;
    float top_at = 0.0F;
    for (size_t k = 0; k < tel.speed_kmh.size(); ++k) {
        if (tel.speed_kmh[k] > top) {
            top = tel.speed_kmh[k];
            top_at = k * kSpacingM;
        }
    }
    run.top_speed_kmh = std::round(top);
    run.top_speed_at_m = top_at;

    for (int i = 0; i < count; ++i) {
        const Segment& seg = track.segments[static_cast<size_t>(i)];
        const SegmentInfo& s = info[static_cast<size_t>(i)];
        const float ref_t = ref.section_times_s[static_cast<size_t>(i)];
        SectionResult r;
        r.seq = seg.seq;
        r.time_s = ref_t * factor[static_cast<size_t>(i)];
        const float a = track.SegmentStartM(i);
        const float b = a + seg.length_m;
        float lo = 1e9F;
        for (size_t k = static_cast<size_t>(a / kSpacingM);
             k < tel.speed_kmh.size() && k * kSpacingM <= b; ++k) {
            lo = std::min(lo, tel.speed_kmh[k]);
        }
        r.min_speed_kmh = std::round(lo < 1e8F ? lo : s.vmin_ref);
        if (seg.type == SegmentType::Braking && seg.length_m > 0.0F) {
            const float v0 = RefSpeedAt(ref, a) / factor[static_cast<size_t>(i)] / 3.6F;
            const float v1 = RefSpeedAt(ref, b) / factor[static_cast<size_t>(i)] / 3.6F;
            r.peak_brake_g = std::clamp((v0 * v0 - v1 * v1) / (2.0F * seg.length_m) / 9.81F, 0.0F, 6.0F);
            r.peak_brake_g = std::round(r.peak_brake_g * 10.0F) / 10.0F;
        }

        // Which settings moved this section, against the baseline car.
        const float base_t = ref_t * Factor(base, s, rain);
        struct Moved {
            Setting setting;
            float seconds;
        };
        std::vector<Moved> moved;
        for (Setting setting : {Setting::Wings, Setting::Package, Setting::Tires, Setting::Power,
                                Setting::Brakes, Setting::Mass}) {
            CarFactors without = car;
            ResetSetting(without, setting);
            const float seconds = r.time_s - ref_t * Factor(without, s, rain);
            if (std::fabs(seconds) >= 0.005F) moved.push_back({setting, seconds});
        }
        std::sort(moved.begin(), moved.end(), [](const Moved& x, const Moved& y) {
            return std::fabs(x.seconds) > std::fabs(y.seconds);
        });
        if (moved.size() > 3) moved.resize(3);
        float shown = 0.0F;
        for (const Moved& m : moved) {
            Effect e;
            e.setting = SettingName(m.setting);
            e.value = SettingValue(m.setting, vehicle);
            e.description = Describe(m.setting, seg.type, m.seconds < 0.0F);
            e.seconds = std::round(m.seconds * 1000.0F) / 1000.0F;
            shown += e.seconds;
            r.effects.push_back(e);
        }
        r.other_effects_s = std::round(((r.time_s - base_t) - shown) * 1000.0F) / 1000.0F;
        r.time_s = std::round(r.time_s * 1000.0F) / 1000.0F;
        run.sections.push_back(r);
        run.lap_time_s += r.time_s;
        const int sector = std::clamp(seg.sector, 1, 3);
        run.sector_times_s[sector - 1] += r.time_s;
        if (top_at >= a && top_at < b) {
            run.top_speed_note = "On " + seg.name;
        }
    }
    *out = run;
    return true;
}
