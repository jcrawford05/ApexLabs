#include "apex/physics/types.h"

#include <set>

#include "apex/physics/numeric.h"

namespace apex::physics {

std::optional<double> RegulationEra::Number(const std::string& key) const {
    const auto it = rules.find(key);
    if (it == rules.end() || !it->second.is_number) return std::nullopt;
    return it->second.number;
}

double TrackModel::LengthM() const {
    PySum s;
    for (const TrackSegment& seg : segments) s.Add(seg.length_m);
    return s.Result();
}

int TrackModel::CornerCount() const {
    int n = 0;
    for (const TrackSegment& seg : segments) n += seg.type == "corner" ? 1 : 0;
    return n;
}

int TrackModel::SectorCount() const {
    std::set<int> sectors;
    for (const TrackSegment& seg : segments) sectors.insert(seg.sector);
    return static_cast<int>(sectors.size());
}

double RunSolution::TotalTimeS() const {
    PySum s;
    for (const LapSolution& lap : laps) s.Add(lap.lap_time_s);
    return s.Result();
}

int RunSolution::FastestLapIndex() const {
    int best = 0;
    for (int i = 1; i < static_cast<int>(laps.size()); ++i) {
        if (laps[i].lap_time_s < laps[best].lap_time_s) best = i;
    }
    return best;
}

}  // namespace apex::physics
