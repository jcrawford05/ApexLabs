#include "track_map.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>
#include <string>

namespace {

constexpr float kDesignW = 840.0f;
constexpr float kDesignH = 504.0f;
constexpr float kMargin = 56.0f;
constexpr float kMarkerOffset = 30.0f;
constexpr float kMarkerSpacing = 30.0f;

// Centre line in metres (+y north) for tracks without stored geometry:
// straights go forward, corners turn by length / radius.
std::vector<ImVec2> WalkSegments(const Track& track) {
    std::vector<ImVec2> pts;
    float x = 0, y = 0, heading = 0;
    pts.push_back(ImVec2(x, y));
    for (const Segment& s : track.segments) {
        const int steps = std::max(1, int(s.length_m / 10.0f));
        float turn = 0;
        if (s.type == SegmentType::Corner && s.radius_m > 0) {
            turn = s.length_m / s.radius_m * (s.direction == "left" ? 1.0f : -1.0f);
        }
        for (int k = 0; k < steps; ++k) {
            heading += turn / steps;
            x += std::cos(heading) * s.length_m / steps;
            y += std::sin(heading) * s.length_m / steps;
            pts.push_back(ImVec2(x, y));
        }
    }
    // Spread the gap between the end and the start over the lap so it closes.
    const ImVec2 gap(pts.back().x - pts.front().x, pts.back().y - pts.front().y);
    const size_t n = pts.size() - 1;
    for (size_t i = 0; i <= n; ++i) {
        const float f = float(i) / float(n);
        pts[i] = ImVec2(pts[i].x - gap.x * f, pts[i].y - gap.y * f);
    }
    pts.pop_back();
    return pts;
}

float Dist(ImVec2 a, ImVec2 b) { return std::hypot(b.x - a.x, b.y - a.y); }

TrackGeometry Build(const Track& track) {
    TrackGeometry g;
    g.design_size = ImVec2(kDesignW, kDesignH);
    const int count = int(track.segments.size());
    if (count == 0) return g;

    // Closed centre line in metres, then flipped (screen y points down) and
    // fitted into the design canvas.
    std::vector<ImVec2> loop;
    if (track.geometry.size() >= 8) {
        for (const TrackPoint& p : track.geometry) loop.push_back(ImVec2(p.x, p.y));
    } else {
        loop = WalkSegments(track);
    }
    // Turn the track so it fills the wide canvas (Monza is tall and narrow
    // with north up), then flip y for the screen.
    float best_angle = 0.0f, best_scale = 0.0f;
    for (int step = 0; step < 36; ++step) {
        const float a = step * 3.14159265f / 36.0f, c = std::cos(a), sn = std::sin(a);
        ImVec2 l(FLT_MAX, FLT_MAX), h(-FLT_MAX, -FLT_MAX);
        for (ImVec2 p : loop) {
            const ImVec2 r(p.x * c - p.y * sn, p.x * sn + p.y * c);
            l = ImVec2(std::min(l.x, r.x), std::min(l.y, r.y));
            h = ImVec2(std::max(h.x, r.x), std::max(h.y, r.y));
        }
        const float fit = std::min((kDesignW - kMargin * 2) / std::max(h.x - l.x, 1.0f),
                                   (kDesignH - kMargin * 2) / std::max(h.y - l.y, 1.0f));
        if (fit > best_scale * 1.02f) {  // prefer the original orientation on ties
            best_scale = fit;
            best_angle = a;
        }
    }
    ImVec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
    for (ImVec2& p : loop) {
        const float c = std::cos(best_angle), sn = std::sin(best_angle);
        p = ImVec2(p.x * c - p.y * sn, p.x * sn + p.y * c);
        p.y = -p.y;
        lo = ImVec2(std::min(lo.x, p.x), std::min(lo.y, p.y));
        hi = ImVec2(std::max(hi.x, p.x), std::max(hi.y, p.y));
    }
    const float w = std::max(hi.x - lo.x, 1.0f), h = std::max(hi.y - lo.y, 1.0f);
    const float scale = std::min((kDesignW - kMargin * 2) / w, (kDesignH - kMargin * 2) / h);
    const ImVec2 offset((kDesignW - w * scale) * 0.5f - lo.x * scale,
                        (kDesignH - h * scale) * 0.5f - lo.y * scale);
    for (ImVec2& p : loop) p = ImVec2(offset.x + p.x * scale, offset.y + p.y * scale);
    loop.push_back(loop.front());  // close

    // Distance along the drawn line, matched to the track's length.
    std::vector<float> along(loop.size(), 0.0f);
    for (size_t i = 1; i < loop.size(); ++i) along[i] = along[i - 1] + Dist(loop[i - 1], loop[i]);
    const float per_m = along.back() / std::max(track.LengthM(), 1.0f);
    auto point_at = [&](float d) {
        d = std::clamp(d, 0.0f, along.back());
        size_t i = std::upper_bound(along.begin(), along.end(), d) - along.begin();
        i = std::clamp<size_t>(i, 1, loop.size() - 1);
        const float span = along[i] - along[i - 1];
        const float f = span > 0 ? (d - along[i - 1]) / span : 0.0f;
        return ImVec2(loop[i - 1].x + (loop[i].x - loop[i - 1].x) * f,
                      loop[i - 1].y + (loop[i].y - loop[i - 1].y) * f);
    };
    ImVec2 centre(0, 0);
    for (size_t i = 0; i + 1 < loop.size(); ++i) centre = ImVec2(centre.x + loop[i].x, centre.y + loop[i].y);
    centre = ImVec2(centre.x / float(loop.size() - 1), centre.y / float(loop.size() - 1));
    // Unit normal at a distance, pointing away from the middle of the track.
    auto outward = [&](float d) {
        const ImVec2 a = point_at(d - 4.0f), b = point_at(d + 4.0f), p = point_at(d);
        ImVec2 n(-(b.y - a.y), b.x - a.x);
        const float len = std::max(std::hypot(n.x, n.y), 0.001f);
        n = ImVec2(n.x / len, n.y / len);
        if ((p.x - centre.x) * n.x + (p.y - centre.y) * n.y < 0) n = ImVec2(-n.x, -n.y);
        return n;
    };

    for (int i = 0; i < count; ++i) {
        const float a = track.SegmentStartM(i) * per_m;
        const float b = (i + 1 == count) ? along.back() : track.SegmentStartM(i + 1) * per_m;
        std::vector<ImVec2> sec{point_at(a)};
        for (size_t k = 0; k < loop.size(); ++k)
            if (along[k] > a && along[k] < b) sec.push_back(loop[k]);
        sec.push_back(point_at(b));
        g.sections.push_back(sec);

        const float mid = (a + b) * 0.5f;
        const ImVec2 p = point_at(mid), n = outward(mid);
        const ImVec2 m(p.x + n.x * kMarkerOffset, p.y + n.y * kMarkerOffset);
        bool clear = true;
        for (size_t k = 0; k < g.markers.size(); ++k)
            if (g.marker_visible[k] && Dist(g.markers[k], m) < kMarkerSpacing) clear = false;
        for (const auto& s : g.sections)
            for (ImVec2 q : s)
                if (Dist(q, m) < kMarkerOffset * 0.6f) clear = false;
        g.markers.push_back(m);
        g.marker_visible.push_back(clear);
    }

    auto tick = [&](float d, float half) {
        const ImVec2 p = point_at(d), n = outward(d);
        return TrackGeometry::Tick{ImVec2(p.x - n.x * half, p.y - n.y * half),
                                   ImVec2(p.x + n.x * half, p.y + n.y * half)};
    };
    const TrackGeometry::Tick sf = tick(0.0f, 18.0f);
    g.start_finish[0] = sf.a;
    g.start_finish[1] = sf.b;
    const ImVec2 sf_n = outward(0.0f);
    g.labels.push_back({ImVec2(sf.b.x + sf_n.x * 14 - 12, sf.b.y + sf_n.y * 14 - 8), "S/F"});
    for (int i = 1; i < count; ++i) {
        const int from = track.segments[i - 1].sector, to = track.segments[i].sector;
        if (from == to) continue;
        const float d = track.SegmentStartM(i) * per_m;
        g.sector_ticks.push_back(tick(d, 18.0f));
        const ImVec2 p = point_at(d), n = outward(d);
        const std::string text = "S" + std::to_string(from) + " | S" + std::to_string(to);
        g.labels.push_back({ImVec2(p.x + n.x * 40 - 24, p.y + n.y * 40 - 8), text});
    }
    return g;
}

float DistToSegment(ImVec2 p, ImVec2 a, ImVec2 b) {
    ImVec2 ab(b.x - a.x, b.y - a.y), ap(p.x - a.x, p.y - a.y);
    float len2 = ab.x * ab.x + ab.y * ab.y;
    float t = len2 > 0 ? std::clamp((ap.x * ab.x + ap.y * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
    float dx = a.x + ab.x * t - p.x, dy = a.y + ab.y * t - p.y;
    return std::sqrt(dx * dx + dy * dy);
}

}  // namespace

const TrackGeometry& GeometryFor(const Track& track) {
    // Keyed by everything the shape depends on, so an edited track rebuilds.
    static std::map<std::string, TrackGeometry> cache;
    std::string key = track.name + "|" + std::to_string(track.geometry.size());
    for (const Segment& s : track.segments) {
        key += "|" + std::to_string(int(s.length_m)) + s.direction + std::to_string(s.sector) +
            std::to_string(int(s.radius_m));
    }
    auto it = cache.find(key);
    if (it == cache.end()) it = cache.emplace(key, Build(track)).first;
    return it->second;
}

MapTransform FitTrack(const TrackGeometry& g, ImVec2 rect_min, ImVec2 rect_size, float margin) {
    // Fit the drawn track (not the whole design canvas) into the rectangle.
    ImVec2 lo(FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX);
    for (const auto& sec : g.sections)
        for (ImVec2 p : sec) {
            lo = ImVec2(std::min(lo.x, p.x), std::min(lo.y, p.y));
            hi = ImVec2(std::max(hi.x, p.x), std::max(hi.y, p.y));
        }
    float w = hi.x - lo.x, h = hi.y - lo.y;
    float scale = std::min((rect_size.x - margin * 2) / w, (rect_size.y - margin * 2) / h);
    MapTransform t;
    t.scale = scale;
    t.offset = ImVec2(rect_min.x + (rect_size.x - w * scale) * 0.5f - lo.x * scale,
                      rect_min.y + (rect_size.y - h * scale) * 0.5f - lo.y * scale);
    return t;
}

int HitTestSection(const TrackGeometry& g, const MapTransform& t, ImVec2 mouse, float max_dist) {
    int best = -1;
    float best_d = max_dist;
    for (int i = 0; i < int(g.sections.size()); ++i) {
        const auto& sec = g.sections[i];
        for (size_t k = 1; k < sec.size(); ++k) {
            float d = DistToSegment(mouse, t(sec[k - 1]), t(sec[k]));
            if (d < best_d) {
                best_d = d;
                best = i;
            }
        }
        if (i >= int(g.markers.size()) || !g.marker_visible[i]) continue;
        float dm = std::hypot(mouse.x - t(g.markers[i]).x, mouse.y - t(g.markers[i]).y);
        if (dm < 15 * t.scale && dm < best_d) {
            best_d = dm;
            best = i;
        }
    }
    return best;
}
