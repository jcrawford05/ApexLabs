#include "track_setup.h"

#include <algorithm>
#include <cmath>

float Track::ElevationRangeM() const {
    float low = 0.0F;
    float high = 0.0F;
    bool any = false;
    for (const TrackPoint& p : geometry) {
        low = any ? std::min(low, p.z) : p.z;
        high = any ? std::max(high, p.z) : p.z;
        any = true;
    }
    return high - low;
}

float Track::LengthM() const {
    float total = 0.0F;
    for (const Segment& segment : segments) {
        total += segment.length_m;
    }
    return total;
}

float Track::SegmentStartM(int index) const {
    float start = 0.0F;
    const int count = static_cast<int>(segments.size());
    for (int i = 0; i < index && i < count; ++i) {
        start += segments[static_cast<size_t>(i)].length_m;
    }
    return start;
}

int Track::Corners() const {
    return static_cast<int>(std::count_if(
        segments.begin(),
        segments.end(),
        [](const Segment& segment) {
            return segment.type == SegmentType::Corner;
        }));
}

float Track::LongestStraightM() const {
    float best = 0.0F;
    for (const Segment& segment : segments) {
        if (segment.type == SegmentType::Straight) {
            best = std::max(best, segment.length_m);
        }
    }
    return best;
}

const char* Track::Character() const {
    float straight = 0.0F;
    for (const Segment& segment : segments) {
        if (segment.type != SegmentType::Corner) {
            straight += segment.length_m;
        }
    }
    const float share = LengthM() > 0.0F ? straight / LengthM() : 0.0F;
    if (share > 0.65F) {
        return "Power Heavy";
    }
    if (share < 0.45F) {
        return "Corner Heavy";
    }
    return "Balanced";
}

const char* WeatherPresetName(WeatherPreset preset) {
    switch (preset) {
        case WeatherPreset::Dry:
            return "Dry";
        case WeatherPreset::Overcast:
            return "Overcast";
        case WeatherPreset::LightRain:
            return "Light rain";
        case WeatherPreset::Wet:
            return "Wet";
    }
    return "Dry";
}

const char* SegmentTypeName(SegmentType type) {
    switch (type) {
        case SegmentType::Straight:
            return "Straight";
        case SegmentType::Braking:
            return "Braking";
        case SegmentType::Corner:
            return "Corner";
    }
    return "";
}

